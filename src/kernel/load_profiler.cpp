/**
 * @file        kernel/load_profiler.cpp
 *
 * @license     BSD 3-Clause License
 *              See LICENSE file in the project root for full license text.
 */

#include "kernel/load_profiler.h"

#include <algorithm>
#include <cstddef>
#include <format>
#include <functional>
#include <iterator>
#include <string_view>
#include <utility>

#include <rex/kernel/object/kernel_thread.h>
#include <rex/platform.h>
#include <rex/platform/thread.h>

#include "kernel/categories.h"

#if REX_PLATFORM_WIN32
#include <windows.h>

#include <dbghelp.h>
#include <tlhelp32.h>
#endif

namespace rex::kernel {

namespace {

using namespace std::chrono_literals;

constexpr u64 kCheckPeriodUs = 25'000;
constexpr u64 kReportPeriodUs = 1'000'000;
constexpr auto kSamplePeriod = 2ms;
/** Stack words a sample reads. A wait reads the whole buffer. */
constexpr size_t kSampleStackWords = 1024;
constexpr size_t kMaxSampledThreads = 4;
constexpr size_t kMaxChain = 8;

enum Counter : u8 {
  kReadCalls,
  kReadBytes,
  kReadUs,
  kSleepCalls,
  kSleepUs,
  kSleepAskedUs,
  kWaitCalls,
  kWaitUs,
  kYields,
  kCounterCount,
};

using Counts = std::array<u64, kCounterCount>;

f64 Milliseconds(u64 us) {
  return static_cast<f64>(us) / 1000.0;
}

f64 Megabytes(u64 bytes) {
  return static_cast<f64>(bytes) / (1024.0 * 1024.0);
}

}  // namespace

struct ThreadStats : public NonCopyable {
  ThreadStats()
      : guest_id(KernelThread::IsInThread() ? KernelThread::GetCallingThread()->GetThreadID() : 0),
        host_id(platform::GetCallerSystemThreadID()) {
#if REX_PLATFORM_WIN32
    handle = OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_QUERY_INFORMATION,
                        FALSE, host_id);
#endif
  }

#if REX_PLATFORM_WIN32
  ~ThreadStats() {
    if (handle) {
      CloseHandle(handle);
    }
  }

  HANDLE handle = nullptr;
#endif

  void Add(Counter counter, u64 value) {
    counters[counter].fetch_add(value, std::memory_order_relaxed);
  }

  const u32 guest_id;
  const u32 host_id;
  std::array<std::atomic<u64>, kCounterCount> counters{};

  /** The wait in progress, when wait_start_us is not 0. */
  std::atomic<u64> wait_seq{0};
  std::atomic<u64> wait_start_us{0};
  std::atomic<WaitKind> wait_kind{WaitKind::kSleep};
  std::atomic<u32> wait_object{0};
  std::atomic<u32> wait_count{0};
  std::atomic<const char*> wait_what{""};
  /** The last wait that ended. */
  std::atomic<u64> wait_end_seq{0};
  std::atomic<u64> wait_end_us{0};

  /** The rest is used by the profiler thread only. */
  Counts reported{};
  struct LongWait {
    bool open = false;
    u64 seq = 0;
    u64 start_us = 0;
    std::string text;
    std::string stack;
  };
  LongWait long_wait;

  std::string DescribeCurrentWait() const {
    return DescribeWait(
        wait_kind.load(std::memory_order_relaxed), wait_object.load(std::memory_order_relaxed),
        wait_what.load(std::memory_order_relaxed), wait_count.load(std::memory_order_relaxed));
  }
};

namespace {

std::mutex g_threads_mutex;
std::vector<std::shared_ptr<ThreadStats>> g_threads;

std::atomic<u64> g_last_swap_us{0};
std::atomic<u64> g_swap_count{0};
std::atomic<u64> g_longest_swap_gap_us{0};

/** Returns the counters of the calling thread. */
ThreadStats& Stats() {
  thread_local const std::shared_ptr<ThreadStats> stats = [] {
    auto created = std::make_shared<ThreadStats>();
    std::lock_guard lock(g_threads_mutex);
    g_threads.push_back(created);
    return created;
  }();
  return *stats;
}

std::vector<std::shared_ptr<ThreadStats>> GetThreads() {
  std::lock_guard lock(g_threads_mutex);
  return g_threads;
}

/** Drops the counters that only the list still holds, whose threads have ended. */
void DropEndedThreads() {
  std::lock_guard lock(g_threads_mutex);
  std::erase_if(g_threads, [](const auto& stats) { return stats.use_count() == 1; });
}

/**
 * Copies the instruction pointer and the top of the stack of a thread.
 *
 * @param pc Receives the instruction pointer, 0 when the thread can't be read.
 * @return The part of the buffer that was filled.
 */
std::span<const u64> ReadStack([[maybe_unused]] const ThreadStats& stats,
                               [[maybe_unused]] std::span<u64> buffer, u64& pc) {
  pc = 0;
#if REX_PLATFORM_WIN32
  if (!stats.handle || SuspendThread(stats.handle) == static_cast<DWORD>(-1)) {
    return {};
  }
  // No allocation or locking while the thread is suspended.
  CONTEXT context{};
  context.ContextFlags = CONTEXT_CONTROL;
  SIZE_T bytes = 0;
  if (GetThreadContext(stats.handle, &context)) {
#if REX_ARCH_AMD64
    pc = context.Rip;
    const u64 sp = context.Rsp;
#elif REX_ARCH_ARM64
    pc = context.Pc;
    const u64 sp = context.Sp;
#endif
    // Near the top of the stack only a smaller part can be read.
    for (SIZE_T size = buffer.size_bytes(); size >= 256; size /= 4) {
      // NOLINTNEXTLINE(performance-no-int-to-ptr): CONTEXT stores the stack pointer as a DWORD64
      if (ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<const void*>(sp), buffer.data(),
                            size, &bytes)) {
        break;
      }
      bytes = 0;
    }
  }
  ResumeThread(stats.handle);
  return buffer.first(bytes / sizeof(u64));
#else
  return {};
#endif
}

/**
 * Returns the addresses in recompiled code, innermost first, without repeats in a row. They are
 * found by scanning the stack for return addresses, so an odd stale entry is possible.
 */
std::vector<u64> GameFrames(u64 pc, std::span<const u64> stack, size_t limit) {
  std::vector<u64> frames;
  const auto add = [&](u64 address) {
    if (frames.size() < limit && ppc::IsRecompiledCode(address) &&
        (frames.empty() || frames.back() != address)) {
      frames.push_back(address);
    }
  };
  add(pc);
  for (const u64 word : stack) {
    add(word);
  }
  return frames;
}

/**
 * Names an address with the debug symbols next to the executable.
 *
 * @param exports Whether the nearest exported name is good enough.
 * @return The name, empty when there is none.
 */
std::string FindDebugSymbol([[maybe_unused]] u64 address, [[maybe_unused]] bool exports) {
#if REX_PLATFORM_WIN32
  using SymFromAddrFn = BOOL(WINAPI*)(HANDLE, DWORD64, PDWORD64, PSYMBOL_INFO);
  static const SymFromAddrFn sym_from_addr = []() -> SymFromAddrFn {
    using SymSetOptionsFn = DWORD(WINAPI*)(DWORD);
    using SymInitializeFn = BOOL(WINAPI*)(HANDLE, PCSTR, BOOL);
    HMODULE dbghelp = LoadLibraryW(L"dbghelp.dll");
    if (!dbghelp) {
      return nullptr;
    }
    const auto set_options =
        reinterpret_cast<SymSetOptionsFn>(GetProcAddress(dbghelp, "SymSetOptions"));
    const auto initialize =
        reinterpret_cast<SymInitializeFn>(GetProcAddress(dbghelp, "SymInitialize"));
    if (set_options) {
      set_options(SYMOPT_UNDNAME | SYMOPT_DEFERRED_LOADS);
    }
    if (!initialize || !initialize(GetCurrentProcess(), nullptr, TRUE)) {
      return nullptr;
    }
    return reinterpret_cast<SymFromAddrFn>(GetProcAddress(dbghelp, "SymFromAddr"));
  }();
  if (!sym_from_addr) {
    return {};
  }
  alignas(SYMBOL_INFO) std::array<char, sizeof(SYMBOL_INFO) + 256> buffer{};
  auto* symbol = reinterpret_cast<SYMBOL_INFO*>(buffer.data());
  symbol->SizeOfStruct = sizeof(SYMBOL_INFO);
  symbol->MaxNameLen = 255;
  DWORD64 displacement = 0;
  if (sym_from_addr(GetCurrentProcess(), address, &displacement, symbol) &&
      (exports || !(symbol->Flags & SYMFLAG_EXPORT))) {
    return symbol->Name;
  }
#endif
  return {};
}

/** Names an address by its module and the offset in it. */
std::string DescribeAddress(u64 address) {
#if REX_PLATFORM_WIN32
  HMODULE module = nullptr;
  std::array<char, MAX_PATH> path{};
  if (GetModuleHandleExA(
          GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
          // NOLINTNEXTLINE(performance-no-int-to-ptr): the flag takes an address
          reinterpret_cast<LPCSTR>(address), &module) &&
      GetModuleFileNameA(module, path.data(), MAX_PATH)) {
    std::string_view name(path.data());
    name.remove_prefix(name.find_last_of("\\/") + 1);
    return std::format("{}+{:#x}", name, address - reinterpret_cast<u64>(module));
  }
#endif
  return std::format("{:#x}", address);
}

}  // namespace

std::string DescribeWait(WaitKind kind, u32 object, const char* what, u32 count) {
  constexpr std::array<std::string_view, 6> kNames = {
      "KeWaitForSingleObject",      "NtWaitForSingleObjectEx",          "KeWaitForMultipleObjects",
      "NtWaitForMultipleObjectsEx", "NtSignalAndWaitForSingleObjectEx", "KeDelayExecutionThread"};
  std::string text = std::format("{} {}", kNames[std::to_underlying(kind)], what);
  if (kind == WaitKind::kSleep) {
    text += std::format(" (asked {} ms)", object / 1000);
  } else {
    text += std::format(" {:#x}", object);
    if (count > 1) {
      text += std::format(" (+{} more objects)", count - 1);
    }
  }
  return text;
}

u32 FindGuestFunction(std::span<const PPCFuncMapping> functions, u64 address) {
  const auto after = std::ranges::upper_bound(
      functions, address, {},
      [](const PPCFuncMapping& function) { return reinterpret_cast<u64>(function.host); });
  return after == functions.begin() ? 0 : static_cast<u32>(std::prev(after)->address);
}

LoadProfiler::LoadProfiler(RuntimeSettings& settings, IThreadRegistry& registry,
                           const LoadBoost& boost, const PPCFuncMapping* functions)
    : settings_(settings), registry_(registry), boost_(boost), function_table_(functions) {
  on_change_ = settings.diag_load_profile.Bind([this](const bool& on) {
    {
      std::lock_guard lock(mutex_);
      on_.store(on, std::memory_order_relaxed);
    }
    wake_.notify_all();
  });
  thread_ = platform::Spawn("Load Profiler", [this](const std::stop_token& stop) { Run(stop); });
}

LoadProfiler::~LoadProfiler() {
  on_change_.Reset();
  on_.store(false, std::memory_order_relaxed);
}

u64 LoadProfiler::NowUs() {
  return static_cast<u64>(std::chrono::duration_cast<std::chrono::microseconds>(
                              std::chrono::steady_clock::now().time_since_epoch())
                              .count()) |
         1;
}

void LoadProfiler::AddRead(u64 bytes, u64 start_us) {
  ThreadStats& stats = Stats();
  stats.Add(kReadCalls, 1);
  stats.Add(kReadBytes, bytes);
  stats.Add(kReadUs, NowUs() - start_us);
}

void LoadProfiler::AddYield() {
  Stats().Add(kYields, 1);
}

void LoadProfiler::NoteSwap() {
  const u64 now = NowUs();
  const u64 previous = g_last_swap_us.exchange(now, std::memory_order_relaxed);
  g_swap_count.fetch_add(1, std::memory_order_relaxed);
  if (previous != 0 && now > previous) {
    const u64 gap = now - previous;
    u64 longest = g_longest_swap_gap_us.load(std::memory_order_relaxed);
    while (gap > longest &&
           !g_longest_swap_gap_us.compare_exchange_weak(longest, gap, std::memory_order_relaxed)) {}
  }
}

void ProfiledWait::Begin(WaitKind kind, u32 object, const char* what, u32 count) {
  ThreadStats& stats = Stats();
  kind_ = kind;
  object_ = object;
  start_us_ = LoadProfiler::NowUs();
  stats.wait_kind.store(kind, std::memory_order_relaxed);
  stats.wait_object.store(object, std::memory_order_relaxed);
  stats.wait_count.store(count, std::memory_order_relaxed);
  stats.wait_what.store(what, std::memory_order_relaxed);
  stats.wait_seq.fetch_add(1, std::memory_order_release);
  stats.wait_start_us.store(start_us_, std::memory_order_release);
}

void ProfiledWait::End() {
  ThreadStats& stats = Stats();
  const u64 now = LoadProfiler::NowUs();
  if (kind_ == WaitKind::kSleep) {
    stats.Add(kSleepCalls, 1);
    stats.Add(kSleepUs, now - start_us_);
    stats.Add(kSleepAskedUs, object_);
  } else {
    stats.Add(kWaitCalls, 1);
    stats.Add(kWaitUs, now - start_us_);
  }
  stats.wait_end_us.store(now, std::memory_order_relaxed);
  stats.wait_end_seq.store(stats.wait_seq.load(std::memory_order_relaxed),
                           std::memory_order_release);
  stats.wait_start_us.store(0, std::memory_order_release);
}

void LoadProfiler::Run(const std::stop_token& stop) {
  bool running = false;
  u64 next_check_us = 0;
  while (!stop.stop_requested()) {
    if (!running || !IsOn()) {
      {
        std::unique_lock lock(mutex_);
        if (!wake_.wait(lock, stop, [] { return IsOn(); })) {
          return;
        }
      }
      Restart();
      running = true;
      continue;
    }
    const bool sampling = settings_.diag_load_profile_sample.Get();
    if (sampling) {
      SampleCode();
    }
    const u64 now = NowUs();
    if (now >= next_check_us) {
      next_check_us = now + kCheckPeriodUs;
      CheckWaits(now);
      LogStalledThreads(now);
    }
    if (now >= last_report_us_ + kReportPeriodUs) {
      LogFinishedWaits();
      LogThreads();
      if (sampling) {
        LogSamples();
      } else {
        samples_.clear();
        sampled_threads_.clear();
      }
      DropEndedThreads();
    }
    platform::SleepFor(sampling ? kSamplePeriod : std::chrono::milliseconds(kCheckPeriodUs / 1000));
  }
}

void LoadProfiler::Restart() {
  for (const auto& stats : GetThreads()) {
    stats->long_wait.open = false;
  }
  finished_waits_.clear();
  samples_.clear();
  sampled_threads_.clear();
  host_threads_ = ReadHostThreads();
  g_last_swap_us.store(0, std::memory_order_relaxed);
  g_swap_count.store(0, std::memory_order_relaxed);
  g_longest_swap_gap_us.store(0, std::memory_order_relaxed);
  last_report_us_ = NowUs();
  next_stall_log_us_ = 0;
}

void LoadProfiler::CheckWaits(u64 now) {
  const u64 min_us = u64{settings_.diag_wait_min_ms.Get()} * 1000;
  for (const auto& stats : GetThreads()) {
    ThreadStats::LongWait& wait = stats->long_wait;
    const u64 seq = stats->wait_seq.load(std::memory_order_acquire);
    const u64 start = stats->wait_start_us.load(std::memory_order_acquire);
    if (wait.open && (start == 0 || seq != wait.seq)) {
      const u64 end_seq = stats->wait_end_seq.load(std::memory_order_acquire);
      const u64 end = stats->wait_end_us.load(std::memory_order_relaxed);
      const u64 duration = (end_seq == wait.seq && end > wait.start_us ? end : now) - wait.start_us;
      FinishedWaits& finished =
          finished_waits_[Label(*stats) + " | " + wait.text + " | " + wait.stack];
      ++finished.count;
      finished.total_us += duration;
      finished.longest_us = std::max(finished.longest_us, duration);
      wait.open = false;
    }
    // The stack of a wait that just became long is read once. The wait may end meanwhile, and
    // still counts.
    if (start != 0 && now > start && now - start >= min_us && !wait.open) {
      wait.open = true;
      wait.seq = seq;
      wait.start_us = start;
      wait.text = stats->DescribeCurrentWait();
      wait.stack = GameStack(*stats);
    }
  }
}

void LoadProfiler::LogStalledThreads(u64 now) {
  const u32 stall = boost_.GetStall();
  if (stall == 0) {
    next_stall_log_us_ = 0;
    return;
  }
  if (now < next_stall_log_us_) {
    return;
  }
  next_stall_log_us_ = now + kReportPeriodUs;
  const u64 last_swap = g_last_swap_us.load(std::memory_order_relaxed);
  const u64 stalled_ms = last_swap != 0 && now > last_swap ? (now - last_swap) / 1000 : 0;
  for (const auto& stats : GetThreads()) {
    if (stats->guest_id == 0) {
      continue;
    }
    const u64 start = stats->wait_start_us.load(std::memory_order_acquire);
    std::string state;
    if (start == 0) {
      state = "not waiting (running, spinning or in a short wait) | " + GameStack(*stats);
    } else {
      const ThreadStats::LongWait& wait = stats->long_wait;
      state = std::format("waiting {} ms in {} | {}", now > start ? (now - start) / 1000 : 0,
                          stats->DescribeCurrentWait(),
                          wait.open && wait.start_us == start ? wait.stack : GameStack(*stats));
    }
    REXKRNL_WARN("[stall-thread] #{} +{} ms {} {}", stall, stalled_ms, Label(*stats), state);
  }
}

void LoadProfiler::LogFinishedWaits() {
  constexpr size_t kMaxLines = 8;
  std::vector<std::pair<std::string, FinishedWaits>> rows(finished_waits_.begin(),
                                                          finished_waits_.end());
  finished_waits_.clear();
  std::ranges::sort(rows, std::ranges::greater{},
                    [](const auto& row) { return row.second.total_us; });
  for (const auto& [text, waits] : std::span(rows).first(std::min(rows.size(), kMaxLines))) {
    REXKRNL_WARN("[wait] {}x total {:.0f} ms (longest {:.0f} ms): {}", waits.count,
                 Milliseconds(waits.total_us), Milliseconds(waits.longest_us), text);
  }
  if (rows.size() > kMaxLines) {
    REXKRNL_WARN("[wait] ... {} more kinds of long wait this second", rows.size() - kMaxLines);
  }
}

void LoadProfiler::LogThreads() {
  struct Row {
    std::shared_ptr<ThreadStats> stats{}; /**< Null for a thread that never called the kernel. */
    std::string label{};
    f64 cpu = 0.0;
    Counts counts{};
  };
  const u64 now = NowUs();
  const f64 elapsed_ms = Milliseconds(now - last_report_us_);
  last_report_us_ = now;

  std::unordered_map<u32, HostThread> host_threads = ReadHostThreads();
  std::unordered_map<u32, f64> cpu;
  for (const auto& [id, thread] : host_threads) {
    const auto before = host_threads_.find(id);
    if (before != host_threads_.end() && thread.cpu_100ns >= before->second.cpu_100ns) {
      cpu[id] = static_cast<f64>(thread.cpu_100ns - before->second.cpu_100ns) / 100.0 / elapsed_ms;
    }
  }
  host_threads_ = std::move(host_threads);

  std::vector<Row> rows;
  Counts total{};
  for (const auto& stats : GetThreads()) {
    Row row{.stats = stats};
    for (size_t i = 0; i < kCounterCount; ++i) {
      const u64 count = stats->counters[i].load(std::memory_order_relaxed);
      row.counts[i] = count - std::exchange(stats->reported[i], count);
      total[i] += row.counts[i];
    }
    if (const auto used = cpu.extract(stats->host_id)) {
      row.cpu = used.mapped();
    }
    if (row.cpu >= 2.0 || row.counts[kReadCalls] != 0 || row.counts[kSleepUs] >= 20'000 ||
        row.counts[kWaitUs] >= 20'000 || row.counts[kYields] >= 1000) {
      row.label = Label(*stats);
      rows.push_back(std::move(row));
    }
  }
  // The busy host threads that never called the kernel (GPU, audio).
  for (const auto& [id, used] : cpu) {
    if (used >= 10.0) {
      const std::string& name = host_threads_[id].name;
      rows.push_back({.label = name.empty() ? std::format("host {}", id)
                                            : std::format("host {} '{}'", id, name),
                      .cpu = used});
    }
  }

  f64 game_cpu = 0.0;
  for (const Row& row : rows) {
    if (row.stats && row.stats->guest_id != 0) {
      game_cpu += row.cpu;
    }
  }
  std::ranges::sort(rows, std::ranges::greater{}, &Row::cpu);
  if (rows.size() > 10) {
    rows.resize(10);
  }
  std::string line = std::format(
      "[load-prof] {:.0f} ms: frames {} (longest gap {:.0f} ms), game threads cpu {:.0f}%, "
      "reads {} ({:.1f} MB, {:.0f} ms in reads)",
      elapsed_ms, g_swap_count.exchange(0, std::memory_order_relaxed),
      Milliseconds(g_longest_swap_gap_us.exchange(0, std::memory_order_relaxed)), game_cpu,
      total[kReadCalls], Megabytes(total[kReadBytes]), Milliseconds(total[kReadUs]));
  sampled_threads_.clear();
  for (const Row& row : rows) {
    line += std::format(" | {} cpu {:.0f}%", row.label, row.cpu);
    if (row.counts[kReadCalls] != 0) {
      line += std::format(" read {}x {:.1f}MB {:.0f}ms", row.counts[kReadCalls],
                          Megabytes(row.counts[kReadBytes]), Milliseconds(row.counts[kReadUs]));
    }
    if (row.counts[kSleepCalls] != 0) {
      line +=
          std::format(" sleep {}x {:.0f}ms (asked {:.0f}ms)", row.counts[kSleepCalls],
                      Milliseconds(row.counts[kSleepUs]), Milliseconds(row.counts[kSleepAskedUs]));
    }
    if (row.counts[kWaitCalls] != 0) {
      line += std::format(" wait {}x {:.0f}ms", row.counts[kWaitCalls],
                          Milliseconds(row.counts[kWaitUs]));
    }
    if (row.counts[kYields] != 0) {
      line += std::format(" yield {}x", row.counts[kYields]);
    }
    // The busiest game threads are sampled during the next second.
    if (row.stats && row.stats->guest_id != 0 && row.cpu >= 30.0 &&
        sampled_threads_.size() < kMaxSampledThreads) {
      sampled_threads_.push_back(row.stats);
    }
  }
  REXKRNL_WARN("{}", line);
}

void LoadProfiler::SampleCode() {
  for (const auto& stats : sampled_threads_) {
    u64 pc = 0;
    const auto stack = ReadStack(*stats, std::span(stack_).first(kSampleStackWords), pc);
    if (pc == 0) {
      continue;
    }
    std::vector<u64> frames = GameFrames(pc, stack, kMaxChain);
    Samples& samples = samples_[stats];
    ++samples.count;
    ++samples.leaf[pc];
    if (!frames.empty()) {
      ++samples.game_frame[frames.front()];
      ++samples.chain[std::move(frames)];
    }
  }
}

void LoadProfiler::LogSamples() {
  for (const auto& [stats, samples] : std::exchange(samples_, {})) {
    const std::string label = Label(*stats);
    REXKRNL_WARN("[load-prof-hot] {} ({} samples) | at: {} | in game code: {}", label,
                 samples.count, TopFunctions(samples.leaf, samples.count),
                 TopFunctions(samples.game_frame, samples.count));
    // The most common call chains, innermost first: "a < b" says that b called a.
    std::unordered_map<std::string, u32> by_text;
    for (const auto& [chain, count] : samples.chain) {
      by_text[NameChain(chain, 6)] += count;
    }
    std::vector<std::pair<std::string, u32>> chains(by_text.begin(), by_text.end());
    std::ranges::sort(chains, std::ranges::greater{}, &std::pair<std::string, u32>::second);
    std::string line;
    for (const auto& [text, count] : std::span(chains).first(std::min<size_t>(chains.size(), 3))) {
      line += std::format("{}{:.0f}%: {}", line.empty() ? "" : " ;; ",
                          100.0 * count / samples.count, text);
    }
    if (!line.empty()) {
      REXKRNL_WARN("[load-prof-chain] {} | {}", label, line);
    }
  }
}

std::unordered_map<u32, LoadProfiler::HostThread> LoadProfiler::ReadHostThreads() {
  std::unordered_map<u32, HostThread> threads;
#if REX_PLATFORM_WIN32
  using GetThreadDescriptionFn = HRESULT(WINAPI*)(HANDLE, PWSTR*);
  static const auto get_description = reinterpret_cast<GetThreadDescriptionFn>(
      GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "GetThreadDescription"));
  const HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
  if (snapshot == INVALID_HANDLE_VALUE) {
    return threads;
  }
  THREADENTRY32 entry{};
  entry.dwSize = sizeof(entry);
  for (BOOL more = Thread32First(snapshot, &entry); more; more = Thread32Next(snapshot, &entry)) {
    if (entry.th32OwnerProcessID != GetCurrentProcessId()) {
      continue;
    }
    const HANDLE thread = OpenThread(THREAD_QUERY_LIMITED_INFORMATION, FALSE, entry.th32ThreadID);
    if (!thread) {
      continue;
    }
    FILETIME creation, exit, kernel, user;
    if (GetThreadTimes(thread, &creation, &exit, &kernel, &user)) {
      const auto ticks = [](const FILETIME& time) {
        return (static_cast<u64>(time.dwHighDateTime) << 32) | time.dwLowDateTime;
      };
      HostThread& host = threads[entry.th32ThreadID];
      host.cpu_100ns = ticks(kernel) + ticks(user);
      PWSTR description = nullptr;
      if (get_description && SUCCEEDED(get_description(thread, &description)) && description) {
        for (const wchar_t* c = description; *c && host.name.size() < 40; ++c) {
          host.name.push_back(*c < 128 ? static_cast<char>(*c) : '?');
        }
        LocalFree(description);
      }
    }
    CloseHandle(thread);
  }
  CloseHandle(snapshot);
#endif
  return threads;
}

std::string LoadProfiler::Label(const ThreadStats& stats) {
  if (stats.guest_id == 0) {
    return std::format("host {}", stats.host_id);
  }
  const ThreadPin thread = registry_.Find(stats.guest_id);
  return thread ? std::format("guest {:X} '{}'", stats.guest_id, thread->GetCrashName())
                : std::format("guest {:X}", stats.guest_id);
}

std::string LoadProfiler::GameStack(const ThreadStats& stats) {
  u64 pc = 0;
  const auto stack = ReadStack(stats, stack_, pc);
  if (pc == 0) {
    return "(n/a)";
  }
  std::string text = NameChain(GameFrames(pc, stack, stack_.size()), kMaxChain);
  return text.empty() ? "(no game functions on stack)" : text;
}

const std::string& LoadProfiler::Symbolize(u64 address) {
  const auto [symbol, added] = symbols_.try_emplace(address);
  std::string& name = symbol->second;
  if (!added) {
    return name;
  }
  const bool game_code = ppc::IsRecompiledCode(address);
  name = FindDebugSymbol(address, !game_code);
  if (name.empty() && game_code && function_table_) {
    if (functions_.empty()) {
      for (const PPCFuncMapping* function = function_table_; function->address != 0; ++function) {
        functions_.push_back(*function);
      }
      std::ranges::sort(functions_, {}, [](const PPCFuncMapping& function) {
        return reinterpret_cast<u64>(function.host);
      });
    }
    if (const u32 function = FindGuestFunction(functions_, address)) {
      name = std::format("sub_{:08X}", function);
    }
  }
  if (name.empty()) {
    name = DescribeAddress(address);
  }
  return name;
}

std::string LoadProfiler::NameChain(std::span<const u64> addresses, size_t limit) {
  std::string text;
  std::string_view previous;
  size_t shown = 0;
  for (const u64 address : addresses) {
    const std::string& name = Symbolize(address);
    if (name == previous) {
      continue;
    }
    if (shown == limit) {
      break;
    }
    text += shown != 0 ? " < " : "";
    text += name;
    previous = name;
    ++shown;
  }
  return text;
}

std::string LoadProfiler::TopFunctions(const std::unordered_map<u64, u32>& counts, u32 total) {
  std::unordered_map<std::string, u32> by_name;
  for (const auto& [address, count] : counts) {
    by_name[Symbolize(address)] += count;
  }
  std::vector<std::pair<std::string, u32>> sorted(by_name.begin(), by_name.end());
  std::ranges::sort(sorted, std::ranges::greater{}, &std::pair<std::string, u32>::second);
  std::string text;
  for (const auto& [name, count] : std::span(sorted).first(std::min<size_t>(sorted.size(), 8))) {
    text += std::format("{}{} {:.0f}%", text.empty() ? "" : ", ", name, 100.0 * count / total);
  }
  return text;
}

}  // namespace rex::kernel

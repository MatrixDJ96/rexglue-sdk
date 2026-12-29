/**
 * @file        gpu/xenos/host_perf_log.cpp
 *
 * @license     BSD 3-Clause License
 *              See LICENSE file in the project root for full license text.
 */

#include "gpu/xenos/host_perf_log.h"

#if REX_PLATFORM_GNU_LINUX

#include <cxxabi.h>
#include <dirent.h>
#include <dlfcn.h>
#include <elf.h>
#include <fcntl.h>
#include <link.h>
#include <signal.h>
#include <time.h>
#include <ucontext.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <bit>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <format>
#include <fstream>
#include <functional>
#include <iterator>
#include <string_view>
#include <system_error>
#include <utility>

#include <rex/logging/log_category.h>
#include <rex/platform/file.h>
#include "gpu/xenos/frame_events.h"

namespace rex::gpu {

namespace {

std::string ReadSmallFile(const std::string& path) {
  std::FILE* file = std::fopen(path.c_str(), "rb");
  if (!file) {
    return {};
  }
  char buffer[4096];
  const size_t length = std::fread(buffer, 1, sizeof(buffer), file);
  std::fclose(file);
  return {buffer, length};
}

/** Reads the number at the start of an open sysfs file. */
bool ReadNumber(int fd, u64& value_out) {
  char buffer[24];
  const ssize_t length = pread(fd, buffer, sizeof(buffer) - 1, 0);
  if (length <= 0) {
    return false;
  }
  buffer[length] = '\0';
  value_out = std::strtoull(buffer, nullptr, 10);
  return true;
}

std::string GetLocalTimeText(const char* format) {
  const std::time_t time = std::time(nullptr);
  std::tm local{};
  localtime_r(&time, &local);
  char text[64];
  return {text, std::strftime(text, sizeof(text), format, &local)};
}

/** Calls a function with the ID of each thread of the process. */
template <typename F>
void ForEachThread(F&& function) {
  DIR* directory = opendir("/proc/self/task");
  if (!directory) {
    return;
  }
  while (const dirent* entry = readdir(directory)) {
    if (const int id = std::atoi(entry->d_name); id > 0) {
      function(id);
    }
  }
  closedir(directory);
}

std::string GetThreadName(int id) {
  std::string name = ReadSmallFile(std::format("/proc/self/task/{}/comm", id));
  while (!name.empty() && (name.back() == '\n' || name.back() == ' ')) {
    name.pop_back();
  }
  return name;
}

/** The counters of the report, in the order it has them. */
constexpr auto kWorkEvents = std::to_array<const std::atomic<u64>*>({
    &g_frame_events.texture_loads,
    &g_frame_events.texture_loads_skipped,
    &g_frame_events.upload_bytes,
    &g_frame_events.upload_bytes_skipped,
    &g_frame_events.rt_transfers,
    &g_frame_events.rt_transfer_tiles,
    &g_frame_events.rt_transfers_to_depth,
    &g_frame_events.rt_transfers_skipped,
    &g_frame_events.resolves,
    &g_frame_events.resolve_dump_tiles,
    &g_frame_events.resolves_direct,
    &g_frame_events.resolves_direct_memory_skipped,
    &g_frame_events.resolve_clears,
    &g_frame_events.clears_forwarded,
    &g_frame_events.tile_draws_merged,
    &g_frame_events.texture_loads_gpu_written,
    &g_frame_events.draw_failures,
    &g_frame_events.missing_textures,
    &g_frame_events.memexport_draws_skipped,
    &g_frame_events.memexport_draws_cpu_kept,
    &g_frame_events.occlusion_begun,
    &g_frame_events.occlusion_measured,
    &g_frame_events.occlusion_zero,
    &g_frame_events.occlusion_reported_visible,
    &g_frame_events.occlusion_split,
    &g_frame_events.occlusion_unpaired,
});

std::array<u64, kWorkEvents.size()> ReadWorkEvents() {
  std::array<u64, kWorkEvents.size()> events;
  std::ranges::transform(kWorkEvents, events.begin(), [](const std::atomic<u64>* counter) {
    return counter->load(std::memory_order_relaxed);
  });
  return events;
}

constexpr const char* kProfiledThreadNames[] = {"GPU Commands", "GameThread", "3D Engine",
                                                "GPU Submit"};

/** The interrupted addresses of one thread, written by the signal handler. */
struct ProfileRing {
  static constexpr u32 kSize = 1u << 16;
  std::atomic<u32> head{0};
  std::array<uintptr_t, kSize> pc{};
};
ProfileRing g_profile_rings[std::size(kProfiledThreadNames)];

void ProfileSignalHandler(int /*signal*/, siginfo_t* info, void* context) {
  const int thread = info->si_value.sival_int;
  if (info->si_code != SI_TIMER || thread < 0 ||
      thread >= static_cast<int>(std::size(g_profile_rings))) {
    return;
  }
  const mcontext_t& machine = static_cast<const ucontext_t*>(context)->uc_mcontext;
#if REX_ARCH_AMD64
  const auto pc = static_cast<uintptr_t>(machine.gregs[REG_RIP]);
#elif REX_ARCH_ARM64
  const auto pc = static_cast<uintptr_t>(machine.pc);
#else
  const uintptr_t pc = 0;
#endif
  ProfileRing& ring = g_profile_rings[thread];
  const u32 at = ring.head.load(std::memory_order_relaxed);
  std::atomic_ref(ring.pc[at % ProfileRing::kSize]).store(pc, std::memory_order_relaxed);
  ring.head.store(at + 1, std::memory_order_release);
}

std::string ShortenFunctionName(const std::string& mangled) {
  int status = 0;
  char* demangled = abi::__cxa_demangle(mangled.c_str(), nullptr, nullptr, &status);
  std::string name = status == 0 && demangled ? demangled : mangled;
  std::free(demangled);
  // Its parentheses would cut the name at the parameter list.
  constexpr std::string_view kAnonymous = "(anonymous namespace)::";
  for (size_t at; (at = name.find(kAnonymous)) != std::string::npos;) {
    name.erase(at, kAnonymous.size());
  }
  name.resize(std::min(name.find('('), name.size()));
  if (name.size() > 60) {
    name = "..." + name.substr(name.size() - 57);
  }
  return name;
}

}  // namespace

HostPerfLog::~HostPerfLog() {
  Stop();
  if (profiler_installed_) {
    // Also drops a pending signal, as the driver library with the handler may be unloaded.
    signal(SIGPROF, SIG_IGN);
  }
  for (int fd : {gpu_busy_fd_, power_fd_}) {
    if (fd >= 0) {
      close(fd);
    }
  }
  if (file_) {
    std::fclose(file_);
  }
}

void HostPerfLog::Start(const WorkStats& work) {
  g_frame_events.is_host_perf_logged = true;
  thread_ticks_.clear();
  gpu_busy_sum_ = gpu_busy_samples_ = 0;
  power_sum_ = power_samples_ = 0;
  work_ = work;
  static_assert(std::tuple_size_v<decltype(events_)> == kWorkEvents.size());
  events_ = ReadWorkEvents();
  protect_ = memory::GetProtectStats();
  memory::TakeWatchFaultDetail();
}

void HostPerfLog::Stop() {
  g_frame_events.is_host_perf_logged = false;
  memory::TakeWatchFaultDetail(false);
  StopProfiler();
}

void HostPerfLog::SampleFrame() {
  if (gpu_busy_fd_ == -2) {
    gpu_busy_fd_ = -1;
    for (int card = 0; card < 8 && gpu_busy_fd_ < 0; ++card) {
      gpu_directory_ = std::format("/sys/class/drm/card{}/device", card);
      gpu_busy_fd_ = open((gpu_directory_ + "/gpu_busy_percent").c_str(), O_RDONLY | O_CLOEXEC);
    }
    for (int hwmon = 0; gpu_busy_fd_ >= 0 && hwmon < 16 && power_fd_ < 0; ++hwmon) {
      // The whole APU on the Steam Deck.
      power_fd_ =
          open(std::format("{}/hwmon/hwmon{}/power1_average", gpu_directory_, hwmon).c_str(),
               O_RDONLY | O_CLOEXEC);
    }
  }
  u64 value;
  if (power_fd_ >= 0 && ReadNumber(power_fd_, value)) {
    power_sum_ += value;
    ++power_samples_;
  }
  if (gpu_busy_fd_ >= 0 && ReadNumber(gpu_busy_fd_, value)) {
    gpu_busy_sum_ += value;
    ++gpu_busy_samples_;
  }
}

std::string HostPerfLog::ReportThreads(f64 seconds) {
  std::vector<std::pair<f64, std::string>> busy;
  std::unordered_map<int, u64> ticks_now;
  const f64 ticks_per_second = static_cast<f64>(sysconf(_SC_CLK_TCK));
  ForEachThread([&](int id) {
    const std::string stat = ReadSmallFile(std::format("/proc/self/task/{}/stat", id));
    const size_t name_begin = stat.find('('), name_end = stat.rfind(')');
    if (name_begin == std::string::npos || name_end == std::string::npos || name_end < name_begin) {
      return;
    }
    // User and system time are fields 14 and 15, and field 3 follows the name.
    size_t field = name_end + 2;
    for (int i = 3; i < 14 && field != std::string::npos; ++i) {
      field = stat.find(' ', field);
      field += field != std::string::npos;
    }
    if (field == std::string::npos || field >= stat.size()) {
      return;
    }
    char* next = nullptr;
    u64 ticks = std::strtoull(stat.c_str() + field, &next, 10);
    ticks += std::strtoull(next, nullptr, 10);
    ticks_now[id] = ticks;
    const auto previous = thread_ticks_.find(id);
    if (previous == thread_ticks_.end() || ticks <= previous->second) {
      return;
    }
    const f64 percent =
        100.0 * static_cast<f64>(ticks - previous->second) / ticks_per_second / seconds;
    if (percent >= 1.0) {
      busy.emplace_back(percent, stat.substr(name_begin + 1, name_end - name_begin - 1));
    }
  });
  const bool is_first = thread_ticks_.empty();
  thread_ticks_ = std::move(ticks_now);
  if (is_first) {
    return "threads: (first sample)";
  }
  std::ranges::sort(busy, std::ranges::greater{});
  std::string report = "threads % of a core:";
  for (size_t i = 0; i < busy.size() && i < 10; ++i) {
    report += std::format("{} {} {:.0f}", i ? " |" : "", busy[i].second, busy[i].first);
  }
  return report;
}

std::string HostPerfLog::ReportClocks() {
  std::string report;
  u64 khz_sum = 0, khz_max = 0, cpus = 0;
  for (int cpu = 0; cpu < 64; ++cpu) {
    const std::string text =
        ReadSmallFile(std::format("/sys/devices/system/cpu/cpu{}/cpufreq/scaling_cur_freq", cpu));
    if (text.empty()) {
      if (cpu) {
        break;
      }
      continue;
    }
    const u64 khz = std::strtoull(text.c_str(), nullptr, 10);
    khz_sum += khz;
    khz_max = std::max(khz_max, khz);
    ++cpus;
  }
  if (cpus) {
    report += std::format("; CPU MHz avg {} max {}", khz_sum / cpus / 1000, khz_max / 1000);
  }
  if (gpu_busy_samples_) {
    report += std::format("; GPU busy {}%", gpu_busy_sum_ / gpu_busy_samples_);
    // The current clock is the line with a star, such as "1: 1600Mhz *".
    const std::string clocks = ReadSmallFile(gpu_directory_ + "/pp_dpm_sclk");
    const size_t star = clocks.find('*');
    if (star != std::string::npos) {
      const size_t colon = clocks.rfind(':', star);
      if (colon != std::string::npos) {
        report += std::format(" at {} MHz", std::strtoul(clocks.c_str() + colon + 1, nullptr, 10));
      }
    }
  }
  if (power_samples_) {
    report += std::format("; APU {:.1f} W",
                          static_cast<f64>(power_sum_) / static_cast<f64>(power_samples_) / 1e6);
  }
  gpu_busy_sum_ = gpu_busy_samples_ = 0;
  power_sum_ = power_samples_ = 0;
  return report;
}

std::string HostPerfLog::ReportWork(f64 frames, const WorkStats& work) {
  const auto per_frame = [frames](u64 now, u64 then) {
    return static_cast<u64>(static_cast<f64>(now - then) / frames + 0.5);
  };
  const memory::ProtectStats protect = memory::GetProtectStats();
  const auto events_now = ReadWorkEvents();
  std::array<u64, kWorkEvents.size()> e;
  for (size_t i = 0; i < e.size(); ++i) {
    e[i] = per_frame(events_now[i], events_[i]);
  }
  const WorkStats& w = work;
  const WorkStats& p = work_;
  const auto constants = [&](size_t i) {
    return per_frame(w.constant_uploads[i], p.constant_uploads[i]);
  };
  std::string report = std::format(
      "\n         per frame: {} draws, {} packets, {} pipeline binds, {} render passes, "
      "{:.1f} submissions | texture sets {} written {} reused, constant sets {}, set binds {} | "
      "uploads sys {} vs {} ps {} bool {} fetch {} | mprotect {} ({} KB), watch faults {} | "
      "texture loads {} (+{} unchanged, skipped), {} KB uploaded (+{} KB unchanged, skipped)",
      per_frame(w.draws, p.draws), per_frame(w.packets, p.packets),
      per_frame(w.pipeline_binds, p.pipeline_binds), per_frame(w.render_passes, p.render_passes),
      static_cast<f64>(w.submissions - p.submissions) / frames,
      per_frame(w.texture_sets_written, p.texture_sets_written),
      per_frame(w.texture_sets_reused, p.texture_sets_reused),
      per_frame(w.constant_sets_written, p.constant_sets_written),
      per_frame(w.descriptor_set_binds, p.descriptor_set_binds), constants(0), constants(1),
      constants(2), constants(3), constants(4),
      per_frame(protect.protect_calls, protect_.protect_calls),
      per_frame(protect.protect_bytes, protect_.protect_bytes) / 1024,
      per_frame(protect.watch_faults, protect_.watch_faults), e[0], e[1], e[2] / 1024, e[3] / 1024);

  const memory::WatchFaultDetail faults = memory::TakeWatchFaultDetail();
  if (!faults.threads.empty()) {
    report += "\n         watch faults per frame by thread:";
    for (size_t i = 0; i < faults.threads.size() && i < 6; ++i) {
      const std::string name = GetThreadName(faults.threads[i].first);
      report += std::format("{} {} {:.1f}", i ? "," : "", name.empty() ? "?" : name,
                            static_cast<f64>(faults.threads[i].second) / frames);
    }
    report += "; hottest pages:";
    for (size_t i = 0; i < faults.pages.size() && i < 8; ++i) {
      report += std::format(" {:08X} {:.1f}", faults.pages[i].first,
                            static_cast<f64>(faults.pages[i].second) / frames);
    }
    report += std::format(" ({} pages)", faults.pages.size());
  }

  report += std::format(
      "\n         EDRAM per frame: {} render target copies ({} tiles, {} to depth; +{} "
      "skipped), {} resolves ({} tiles dumped; {} direct to texture, {} of those without the "
      "memory copy), {} resolve clears, {} clears forwarded, {} second-tile draws merged, {} "
      "texture loads of GPU-written data; {} failed draws, {} null-texture fetches; "
      "CPU-computed memexport draws: {} skipped, {} run",
      e[4], e[5], e[6], e[7], e[8], e[9], e[10], e[11], e[12], e[13], e[14], e[15], e[16], e[17],
      e[18], e[19]);
  if (e[20]) {
    report += std::format(
        "\n         occlusion queries per frame: {} begun, {} measured ({} with no samples), {} "
        "reported visible unmeasured, {} splits by a render pass, {} unpaired",
        e[20], e[21], e[22], e[23], e[24], e[25]);
  }

  work_ = work;
  events_ = events_now;
  protect_ = protect;
  return report;
}

std::string HostPerfLog::Report(f64 seconds, u32 frames, const WorkStats& work, bool profile) {
  if (profile) {
    StartProfiler();
  } else {
    StopProfiler();
  }
  std::string report = ReportThreads(seconds) + ReportClocks() + ReportWork(frames, work);
  if (++reports_ % 6 == 0) {  // Every 30 seconds.
    report += ReportProfile();
  }
  return report;
}

void HostPerfLog::WriteFile(const std::string& fps_line, const std::string& host) {
  if (!file_ && !file_failed_) {
    const std::string path = (platform::GetExecutableFolder() / "perf_log.txt").string();
    file_ = std::fopen(path.c_str(), "w");
    if (!file_) {
      file_failed_ = true;
      REXGPU_WARN("[host-perf] cannot write {}", path);
    } else {
      std::fprintf(file_,
                   "Fable II performance log, started %s. One entry every 5 seconds: game frame "
                   "rate, then CPU %% per thread (100 = one full core), CPU and GPU clocks.\n",
                   GetLocalTimeText("%Y-%m-%d %H:%M:%S").c_str());
    }
  }
  if (file_) {
    std::fprintf(file_, "%s %s\n         %s\n", GetLocalTimeText("%H:%M:%S").c_str(),
                 fps_line.c_str(), host.c_str());
    std::fflush(file_);
  }
}

void HostPerfLog::StartProfiler() {
  if (!profiler_installed_) {
    struct sigaction action = {};
    action.sa_sigaction = ProfileSignalHandler;
    action.sa_flags = SA_SIGINFO | SA_RESTART;
    sigemptyset(&action.sa_mask);
    if (sigaction(SIGPROF, &action, nullptr) != 0) {
      return;
    }
    profiler_installed_ = true;
  }
  if (std::ranges::find(profiled_threads_, 0) == profiled_threads_.end()) {
    return;
  }
  // A thread may not exist yet at the first reports.
  ForEachThread([&](int id) {
    const std::string name = GetThreadName(id);
    for (size_t i = 0; i < kProfiledThreadCount; ++i) {
      if (profiled_threads_[i] || !name.starts_with(kProfiledThreadNames[i])) {
        continue;
      }
      // The CPU time clock of another thread, as the kernel encodes it.
      const auto clock = static_cast<clockid_t>((~static_cast<u32>(id) << 3) | 6);
      struct sigevent event = {};
      event.sigev_notify = SIGEV_THREAD_ID;
      event.sigev_signo = SIGPROF;
      event.sigev_value.sival_int = static_cast<int>(i);
      event._sigev_un._tid = id;
      timer_t timer;
      if (timer_create(clock, &event, &timer) != 0) {
        continue;
      }
      struct itimerspec interval = {};
      interval.it_interval.tv_nsec = 1000000;
      interval.it_value.tv_nsec = 1000000;
      if (timer_settime(timer, 0, &interval, nullptr) != 0) {
        timer_delete(timer);
        continue;
      }
      profiled_threads_[i] = id;
      profiler_timers_[i] = timer;
      profiler_consumed_[i] = g_profile_rings[i].head.load(std::memory_order_relaxed);
    }
  });
}

void HostPerfLog::StopProfiler() {
  for (size_t i = 0; i < kProfiledThreadCount; ++i) {
    if (std::exchange(profiled_threads_[i], 0)) {
      timer_delete(profiler_timers_[i]);
    }
  }
}

HostPerfLog::ModuleSymbols HostPerfLog::LoadSymbols(const char* path) {
  ModuleSymbols result;
  std::error_code error;
  const auto size = std::filesystem::file_size(path, error);
  std::vector<char> data(error ? 0 : size);
  std::ifstream file(path, std::ios::binary);
  if (!file.read(data.data(), static_cast<std::streamsize>(data.size()))) {
    return result;
  }
  if (data.size() < sizeof(Elf64_Ehdr)) {
    return result;
  }
  const auto& header = *reinterpret_cast<const Elf64_Ehdr*>(data.data());
  if (std::memcmp(header.e_ident, ELFMAG, SELFMAG) != 0 || header.e_ident[EI_CLASS] != ELFCLASS64 ||
      header.e_shoff > data.size() ||
      header.e_shnum * sizeof(Elf64_Shdr) > data.size() - header.e_shoff) {
    return result;
  }
  const auto* sections = reinterpret_cast<const Elf64_Shdr*>(data.data() + header.e_shoff);
  const auto is_inside = [&](const Elf64_Shdr& section) {
    return section.sh_offset <= data.size() && section.sh_size <= data.size() - section.sh_offset;
  };
  // The packaged libraries keep the full table, others have only the dynamic one.
  for (const u32 type : {SHT_SYMTAB, SHT_DYNSYM}) {
    for (u32 i = 0; i < header.e_shnum && result.symbols.empty(); ++i) {
      if (sections[i].sh_type != type || sections[i].sh_link >= header.e_shnum) {
        continue;
      }
      const Elf64_Shdr& strings = sections[sections[i].sh_link];
      // The names must end inside the file.
      if (!is_inside(sections[i]) || !is_inside(strings) || !strings.sh_size ||
          data[strings.sh_offset + strings.sh_size - 1]) {
        continue;
      }
      const auto* symbols = reinterpret_cast<const Elf64_Sym*>(data.data() + sections[i].sh_offset);
      for (size_t k = 0; k < sections[i].sh_size / sizeof(Elf64_Sym); ++k) {
        if (ELF64_ST_TYPE(symbols[k].st_info) == STT_FUNC && symbols[k].st_value &&
            symbols[k].st_name < strings.sh_size) {
          result.symbols.push_back({symbols[k].st_value, symbols[k].st_size,
                                    data.data() + strings.sh_offset + symbols[k].st_name});
        }
      }
    }
  }
  std::ranges::sort(result.symbols, {}, &ModuleSymbols::Symbol::start);
  return result;
}

const HostPerfLog::LoadedModule* HostPerfLog::FindModule(uintptr_t pc) {
  const auto find = [&]() -> const LoadedModule* {
    const auto found = std::ranges::find_if(modules_, [pc](const LoadedModule& module) {
      return pc >= module.begin && pc < module.end;
    });
    return found != modules_.end() ? &*found : nullptr;
  };
  const LoadedModule* module = find();
  if (!module && !std::exchange(modules_refreshed_, true)) {
    // Not dladdr for each address: it walks the whole symbol table of the game executable.
    modules_.clear();
    dl_iterate_phdr(
        [](dl_phdr_info* info, size_t, void* modules) {
          uintptr_t begin = UINTPTR_MAX, end = 0;
          for (int i = 0; i < info->dlpi_phnum; ++i) {
            const ElfW(Phdr) & segment = info->dlpi_phdr[i];
            if (segment.p_type == PT_LOAD) {
              begin = std::min<uintptr_t>(begin, info->dlpi_addr + segment.p_vaddr);
              end = std::max<uintptr_t>(end, info->dlpi_addr + segment.p_vaddr + segment.p_memsz);
            }
          }
          if (begin < end) {
            static_cast<std::vector<LoadedModule>*>(modules)->push_back(
                {begin, end, info->dlpi_addr, info->dlpi_name ? info->dlpi_name : ""});
          }
          return 0;
        },
        &modules_);
    module = find();
  }
  return module;
}

std::string HostPerfLog::ResolveFunction(uintptr_t pc) {
  const LoadedModule* module = pc ? FindModule(pc) : nullptr;
  if (!module) {
    return "[unknown]";
  }
  if (!module->path.empty() && module->path.find('/') == std::string::npos) {
    // The vDSO has no file, and its symbol table is small.
    Dl_info info = {};
    if (dladdr(reinterpret_cast<void*>(pc), &info) && info.dli_sname) {
      return info.dli_sname;
    }
    return "[" + module->path + "]";
  }
  auto found = module_symbols_.find(module->path);
  if (found == module_symbols_.end()) {
    const char* file = module->path.empty() ? "/proc/self/exe" : module->path.c_str();
    found = module_symbols_.emplace(module->path, LoadSymbols(file)).first;
  }
  const uintptr_t offset = pc - module->bias;
  const auto& symbols = found->second.symbols;
  auto symbol = std::ranges::upper_bound(symbols, offset, {}, &ModuleSymbols::Symbol::start);
  if (symbol != symbols.begin()) {
    --symbol;
    if (offset < symbol->start + std::max<uintptr_t>(symbol->size, 1)) {
      return symbol->name;
    }
  }
  return "[" + (module->path.empty() ? "main" : module->path.substr(module->path.rfind('/') + 1)) +
         "]";
}

std::string HostPerfLog::ReportHotSpots(const std::unordered_map<uintptr_t, u32>& pc_counts,
                                        u32 total) {
  // Inlining folds most of the work of a draw into a few large functions, so the addresses in this
  // library are listed too. llvm-symbolizer maps them to lines with the unstripped library.
  const LoadedModule* library = FindModule(std::bit_cast<uintptr_t>(&ProfileSignalHandler));
  if (!library) {
    return {};
  }
  std::vector<std::pair<uintptr_t, u32>> spots;
  u32 in_library = 0;
  for (const auto& [pc, count] : pc_counts) {
    if (pc >= library->begin && pc < library->end) {
      in_library += count;
      spots.emplace_back(pc - library->bias, count);
    }
  }
  std::erase_if(spots, [min_count = std::max<u32>(2, total / 2000)](const auto& spot) {
    return spot.second < min_count;
  });
  if (spots.empty()) {
    return {};
  }
  std::ranges::sort(spots, std::ranges::greater{}, &std::pair<uintptr_t, u32>::second);
  spots.resize(std::min<size_t>(spots.size(), 300));
  std::ranges::sort(spots);
  std::string report =
      std::format("\n         hot spots {} ({} of {} samples, offset:count):",
                  library->path.substr(library->path.rfind('/') + 1), in_library, total);
  for (size_t i = 0; i < spots.size(); ++i) {
    report +=
        std::format("{}{:x}:{}", i % 12 ? " " : "\n           ", spots[i].first, spots[i].second);
  }
  return report;
}

std::string HostPerfLog::ReportProfile() {
  std::string report;
  modules_refreshed_ = false;
  for (size_t i = 0; i < kProfiledThreadCount; ++i) {
    if (!profiled_threads_[i]) {
      continue;
    }
    ProfileRing& ring = g_profile_rings[i];
    const u32 head = ring.head.load(std::memory_order_acquire);
    const u32 total =
        std::min(head - std::exchange(profiler_consumed_[i], head), ProfileRing::kSize);
    if (!total) {
      continue;
    }
    std::unordered_map<uintptr_t, u32> pc_counts;
    for (u32 k = head - total; k != head; ++k) {
      ++pc_counts[std::atomic_ref(ring.pc[k % ProfileRing::kSize]).load(std::memory_order_relaxed)];
    }
    std::unordered_map<std::string, u32> function_counts;
    for (const auto& [pc, count] : pc_counts) {
      auto name = function_names_.find(pc);
      if (name == function_names_.end()) {
        name = function_names_.emplace(pc, ResolveFunction(pc)).first;
      }
      function_counts[name->second] += count;
    }
    std::vector<std::pair<std::string, u32>> top(function_counts.begin(), function_counts.end());
    std::ranges::sort(top, std::ranges::greater{}, &std::pair<std::string, u32>::second);
    report += std::format("\n         profile {} ({} samples, last 30 s):", kProfiledThreadNames[i],
                          total);
    for (size_t k = 0; k < top.size() && k < 25; ++k) {
      report += std::format("\n           {:5.1f}%  {}", 100.0 * top[k].second / total,
                            ShortenFunctionName(top[k].first));
    }
    if (i == 0) {
      report += ReportHotSpots(pc_counts, total);
    }
  }
  return report;
}

}  // namespace rex::gpu

#endif  // REX_PLATFORM_GNU_LINUX

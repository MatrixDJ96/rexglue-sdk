/**
 * @file        kernel/load_profiler.h
 * @brief       Logs what the threads of the game do during a load
 *
 * @license     BSD 3-Clause License
 *              See LICENSE file in the project root for full license text.
 */

#pragma once

#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <map>
#include <memory>
#include <mutex>
#include <span>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

#include <rex/kernel/runtime_settings.h>
#include <rex/kernel/thread_registry.h>
#include <rex/ppc/recompiled_code.h>
#include <rex/types.h>
#include <rex/utility.h>

#include "kernel/load_boost.h"

namespace rex::kernel {

enum class WaitKind : u8 {
  kKeSingle,
  kNtSingle,
  kKeMultiple,
  kNtMultiple,
  kSignalAndWait,
  kSleep,
};

/**
 * Describes a wait for the log.
 *
 * @param object The guest address or the handle of the first object, or the microseconds asked for
 * by a sleep.
 * @param what The type of the object.
 * @param count The number of objects.
 */
std::string DescribeWait(WaitKind kind, u32 object, const char* what, u32 count);

/**
 * Finds the recompiled function that holds a host address.
 *
 * @param functions The functions of the title, sorted by host address.
 * @return The guest address of the function, 0 when every function starts after the address.
 */
u32 FindGuestFunction(std::span<const PPCFuncMapping> functions, u64 address);

/** What one thread did in the kernel. */
struct ThreadStats;

/**
 * diag_load_profile: counts the disk reads, sleeps, waits and yields of each guest thread, and logs
 * them once a second with the CPU use of the threads ([load-prof]), the long waits ([wait]) and
 * what each game thread does while no frame is presented ([stall-thread]). diag_load_profile_sample
 * adds where the busiest game threads spend their time. The CPU use, the call stacks and the
 * samples are read on Windows only.
 */
class LoadProfiler : public NonCopyable {
 public:
  /**
   * Starts the profiler thread, which sleeps while diag_load_profile is off.
   *
   * @param settings The settings to follow.
   * @param registry The threads of the title, for their names.
   * @param boost The load boost, which finds the stalls.
   * @param functions The recompiled functions, ended by address 0, or null.
   */
  LoadProfiler(RuntimeSettings& settings, IThreadRegistry& registry, const LoadBoost& boost,
               const PPCFuncMapping* functions);
  ~LoadProfiler();

  /** Whether the calls below are to be made. */
  static bool IsOn() { return on_.load(std::memory_order_relaxed); }

  /** Returns monotonic microseconds, never 0. */
  static u64 NowUs();

  /**
   * Counts a read of the calling thread that ended.
   *
   * @param start_us When it started, from NowUs.
   */
  static void AddRead(u64 bytes, u64 start_us);

  static void AddYield();

  /** Called for every presented frame (VdSwap). */
  static void NoteSwap();

 private:
  struct FinishedWaits {
    u32 count = 0;
    u64 total_us = 0;
    u64 longest_us = 0;
  };
  /** The code samples of one thread. */
  struct Samples {
    u32 count = 0;
    std::unordered_map<u64, u32> leaf;
    std::unordered_map<u64, u32> game_frame;
    std::map<std::vector<u64>, u32> chain; /**< Recompiled code on the stack, innermost first. */
  };
  struct HostThread {
    u64 cpu_100ns = 0;
    std::string name;
  };

  void Run(const std::stop_token& stop);
  /** Forgets what was gathered before a pause. */
  void Restart();
  void CheckWaits(u64 now);
  void LogStalledThreads(u64 now);
  void LogFinishedWaits();
  void LogThreads();
  void SampleCode();
  void LogSamples();

  /** Returns the CPU time and the name of each thread of the process, empty but on Windows. */
  static std::unordered_map<u32, HostThread> ReadHostThreads();

  std::string Label(const ThreadStats& stats);
  /** Names the game functions on the stack of a thread, innermost first. */
  std::string GameStack(const ThreadStats& stats);
  const std::string& Symbolize(u64 address);
  std::string NameChain(std::span<const u64> addresses, size_t limit);
  std::string TopFunctions(const std::unordered_map<u64, u32>& counts, u32 total);

  static inline std::atomic<bool> on_{false};

  const RuntimeSettings& settings_;
  IThreadRegistry& registry_;
  const LoadBoost& boost_;
  const PPCFuncMapping* function_table_;

  /** Everything up to mutex_ is used by the profiler thread only. */
  std::vector<PPCFuncMapping> functions_; /**< Sorted by host address, filled at first use. */
  std::unordered_map<u64, std::string> symbols_;
  std::map<std::string, FinishedWaits> finished_waits_; /**< By thread, wait and stack. */
  std::unordered_map<u32, HostThread> host_threads_;    /**< As of the last report. */
  std::vector<std::shared_ptr<ThreadStats>> sampled_threads_;
  std::map<std::shared_ptr<ThreadStats>, Samples> samples_;
  std::array<u64, 4096> stack_{};
  u64 last_report_us_ = 0;
  u64 next_stall_log_us_ = 0;

  std::mutex mutex_; /**< Held to set on_, so that the thread can't miss the change. */
  std::condition_variable_any wake_;
  ScopeGuard on_change_;
  std::jthread thread_; /**< Last, so that it ends before the rest is destroyed. */
};

/** Times a wait or a sleep of the calling thread, from Begin to its destruction. */
class ProfiledWait : public NonCopyable {
 public:
  ProfiledWait() = default;
  ~ProfiledWait() {
    if (start_us_ != 0) {
      End();
    }
  }

  /**
   * Call it only when LoadProfiler::IsOn.
   *
   * @param object As for DescribeWait.
   * @param what The type of the object, a string literal.
   */
  void Begin(WaitKind kind, u32 object, const char* what, u32 count);

 private:
  void End();

  u64 start_us_ = 0; /**< 0 when not begun. */
  WaitKind kind_ = WaitKind::kSleep;
  u32 object_ = 0;
};

}  // namespace rex::kernel

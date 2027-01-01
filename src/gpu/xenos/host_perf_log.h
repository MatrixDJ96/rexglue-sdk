/**
 * @file        gpu/xenos/host_perf_log.h
 * @brief       What the host spent on the frames of a [guest-fps] line (Linux).
 *
 * @license     BSD 3-Clause License
 *              See LICENSE file in the project root for full license text.
 */

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <string>
#include <unordered_map>
#include <vector>

#include <rex/memory/virtual_memory.h>
#include <rex/platform.h>
#include <rex/types.h>

namespace rex::gpu {

/** Running totals of host work per draw. Command processor thread only. */
struct WorkStats {
  u64 packets = 0;
  u64 draws = 0;
  u64 pipeline_binds = 0;
  u64 render_passes = 0;
  u64 submissions = 0;
  u64 texture_sets_written = 0;
  u64 texture_sets_reused = 0;
  u64 constant_sets_written = 0;
  u64 descriptor_set_binds = 0;
  /** System, vertex float, pixel float, bool and loop, fetch. */
  std::array<u64, 5> constant_uploads{};
};

#if REX_PLATFORM_GNU_LINUX

/**
 * Writes the [host-perf] lines that go with the [guest-fps] ones: CPU time per thread, clocks, GPU
 * use, and the host work per frame. Also keeps perf_log.txt and the sampling profiler. Command
 * processor thread only.
 */
class HostPerfLog {
 public:
  HostPerfLog() = default;
  HostPerfLog(const HostPerfLog&) = delete;
  HostPerfLog& operator=(const HostPerfLog&) = delete;
  ~HostPerfLog();

  /** Begins the first window. */
  void Start(const WorkStats& work);
  void Stop();

  /** Samples the GPU use and power. Called at every frame of a window. */
  void SampleFrame();

  /**
   * Returns the lines of the window that ends now and begins the next one.
   *
   * @param profile Whether the profiler runs (gpu.xenos.log_perf_profile).
   */
  std::string Report(f64 seconds, u32 frames, const WorkStats& work, bool profile);

  /** Appends an entry to perf_log.txt next to the executable, replaced at every launch. */
  void WriteFile(const std::string& fps_line, const std::string& host);

 private:
  /** Profiled threads: GPU Commands, GameThread, 3D Engine and GPU Submit. */
  static constexpr size_t kProfiledThreadCount = 4;

  /** Functions of a module by offset from its load base, sorted. */
  struct ModuleSymbols {
    struct Symbol {
      uintptr_t start, size;
      std::string name;
    };
    std::vector<Symbol> symbols;
  };
  struct LoadedModule {
    uintptr_t begin, end; /**< The range of its loaded segments. */
    uintptr_t bias;       /**< Added to its symbol values. */
    std::string path;     /**< Empty for the main program. */
  };

  static ModuleSymbols LoadSymbols(const char* path);

  std::string ReportThreads(f64 seconds);
  std::string ReportClocks();
  std::string ReportWork(f64 frames, const WorkStats& work);

  void StartProfiler();
  void StopProfiler();
  std::string ReportProfile();
  std::string ReportHotSpots(const std::unordered_map<uintptr_t, u32>& pc_counts, u32 total);
  const LoadedModule* FindModule(uintptr_t pc);
  std::string ResolveFunction(uintptr_t pc);

  int gpu_busy_fd_ = -2; /**< -2 when not opened yet, -1 when unavailable. */
  int power_fd_ = -1;
  std::string gpu_directory_;
  u64 gpu_busy_sum_ = 0;
  u32 gpu_busy_samples_ = 0;
  u64 power_sum_ = 0; /**< In microwatts. */
  u32 power_samples_ = 0;
  /** Thread ID to CPU ticks at the last report. */
  std::unordered_map<int, u64> thread_ticks_;

  /** Totals at the last report. */
  WorkStats work_;
  std::array<u64, 26> events_{};
  memory::ProtectStats protect_{};

  std::FILE* file_ = nullptr;
  bool file_failed_ = false;

  std::array<int, kProfiledThreadCount> profiled_threads_{};
  std::array<void*, kProfiledThreadCount> profiler_timers_{};
  std::array<u32, kProfiledThreadCount> profiler_consumed_{};
  bool profiler_installed_ = false;
  u32 reports_ = 0;
  std::unordered_map<std::string, ModuleSymbols> module_symbols_;
  std::unordered_map<uintptr_t, std::string> function_names_;
  std::vector<LoadedModule> modules_;
  bool modules_refreshed_ = false; /**< Listed again during the current report. */
};

#endif  // REX_PLATFORM_GNU_LINUX

}  // namespace rex::gpu

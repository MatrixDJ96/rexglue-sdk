/**
 * @file        kernel/load_boost.h
 * @brief       Runs the guest clock faster for short moments of a load
 *
 * @license     BSD 3-Clause License
 *              See LICENSE file in the project root for full license text.
 */

#pragma once

#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>

#include <rex/kernel/runtime_settings.h>
#include <rex/types.h>
#include <rex/utility.h>

namespace rex::kernel {

/**
 * faster_loading (off by default, EXPERIMENTAL): finds loads from the disk read
 * rate and, only while a load runs, briefly runs the guest clock faster when
 *   - the game thread mostly sleeps (idle_boost), or
 *   - no frame is presented for a while (stall_boost),
 * so guest-time waits and timeouts end sooner.
 */
class LoadBoostPolicy {
 public:
  using TimePoint = std::chrono::steady_clock::time_point;

  struct Sample {
    TimePoint now;
    u64 read_bytes = 0;                          /**< Bytes read since the title started. */
    std::chrono::steady_clock::duration slept{}; /**< Sleep of the watched thread since then. */
    TimePoint last_swap{};                       /**< The epoch before the first swap. */
  };

  /** The settings of the same names, which can change between two samples. */
  struct Config {
    f64 idle_boost = 16.0; /**< 1 or less for off. */
    f64 stall_boost = 8.0; /**< 1 or less for off. */
    std::chrono::seconds idle_boost_window{30};
    std::chrono::seconds stall_boost_max{15};
    u64 load_timer_start_mb = 20;
    std::chrono::seconds load_timer_quiet{5};
    std::chrono::milliseconds diag_stall{250};
    bool log_progress = false; /**< Logs a running load every 5 seconds. */
    bool log_stalls = false;   /**< Logs the [stall] lines. */
  };

  /** Takes a sample, at most kWindow after the one before, and returns the guest time scalar. */
  f64 Update(const Sample& sample, const Config& config);

  /** Ends a running boost and forgets the load, for when every setting that uses it is off. */
  void Stop(TimePoint now);

  /** Returns the number of the stall that runs, 0 for none. */
  u32 GetStall() const { return in_stall_ ? stall_count_ : 0; }

  static constexpr std::chrono::milliseconds kWindow{250};

 private:
  enum class Boost : u8 { kNone, kIdle, kStall };

  /** Finds the start and the end of a load and logs the [load-timer] lines. */
  void UpdateLoad(const Sample& sample, u64 read, const Config& config);
  void UpdateWindow(const Sample& sample, const Config& config);
  void StartBoost(Boost boost, f64 scalar, TimePoint now);
  void EndBoost(const char* reason, TimePoint now);

  Boost boost_ = Boost::kNone;
  f64 scalar_ = 1.0;
  TimePoint boost_since_;

  bool started_ = false;
  Sample window_; /**< The sample that ended the last window. */
  struct Window {
    TimePoint start{};
    u64 read = 0; /**< Bytes. */
  };
  std::array<Window, 4> recent_{}; /**< The last 4 windows, a ring. */
  size_t next_recent_ = 0;
  u32 idle_hits_ = 0;

  /**
   * A load starts when load_timer_start_mb are read within one second and ends after
   * load_timer_quiet_s seconds without reads. While a load runs it keeps the "load session" open,
   * which is what lets the boosts act (they only run in a session).
   */
  bool loading_ = false;
  TimePoint load_start_{};
  TimePoint last_read_;
  TimePoint last_progress_;
  u64 load_start_bytes_ = 0;
  u64 last_read_bytes_ = 0; /**< The bytes read since the title started, at last_read_. */
  u32 load_count_ = 0;
  /** Until when a load session counts as running. */
  TimePoint load_session_until_{};

  bool in_stall_ = false;
  TimePoint stall_last_swap_;
  u32 stall_count_ = 0;
};

/** Feeds a LoadBoostPolicy from the running title and applies the scalar it returns. */
class LoadBoost : public NonCopyable {
 public:
  /**
   * Starts the sampling thread, which sleeps while faster_loading, load_timer and
   * diag_load_profile are off.
   *
   * @param settings The settings to follow, which outlive the object.
   */
  explicit LoadBoost(RuntimeSettings& settings);

  /** Whether reads, sleeps and swaps are to be counted. */
  bool IsActive() const { return on_.load(std::memory_order_relaxed); }

  /** Returns the number of the stall that runs, 0 for none. */
  u32 GetStall() const { return stall_.load(std::memory_order_relaxed); }

  void AddRead(u64 bytes) { read_bytes_.fetch_add(bytes, std::memory_order_relaxed); }

  /** Takes the name that the title gave a guest thread. */
  void NoteThreadName(std::string_view name, u32 thread_id) {
    if (name == idle_thread_) {
      idle_thread_id_.store(thread_id, std::memory_order_relaxed);
    }
  }

  /** Counts a sleep of a guest thread that ended. */
  void AddSleep(u32 thread_id, std::chrono::steady_clock::duration slept) {
    if (thread_id == idle_thread_id_.load(std::memory_order_relaxed)) {
      slept_.fetch_add(slept.count(), std::memory_order_relaxed);
    }
  }

  /** Called for every presented frame (VdSwap), for the stall detector. */
  void NoteSwap() {
    last_swap_.store(std::chrono::steady_clock::now().time_since_epoch().count(),
                     std::memory_order_relaxed);
  }

 private:
  /** Samples until the stop, and leaves the guest clock at normal speed. */
  void Run(const std::stop_token& stop);

  using Ticks = std::chrono::steady_clock::rep;

  const RuntimeSettings& settings_;
  LoadBoostPolicy policy_;
  std::string idle_thread_;
  std::atomic<u32> idle_thread_id_{0};
  std::atomic<u64> read_bytes_{0};
  std::atomic<Ticks> slept_{0};
  std::atomic<Ticks> last_swap_{0};
  std::atomic<u32> stall_{0};
  std::mutex mutex_; /**< Held to set on_, so that the thread can't miss the change. */
  std::condition_variable_any wake_;
  std::atomic<bool> on_{false}; /**< One of the settings that need the thread is on. */
  ScopeGuard on_change_;
  std::jthread thread_; /**< Last, so that it ends before the rest is destroyed. */
};

}  // namespace rex::kernel

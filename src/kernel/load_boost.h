/**
 * @file        kernel/load_boost.h
 * @brief       Runs the guest clock faster while a load only waits on guest time
 *
 * @copyright   Copyright (c) 2026 Tom Clay <tomc@tctechstuff.com>
 *              All rights reserved.
 *
 * @license     BSD 3-Clause License
 *              See LICENSE file in the project root for full license text.
 */

#pragma once

#include <array>
#include <atomic>
#include <chrono>
#include <string>
#include <string_view>
#include <thread>

#include <rex/types.h>
#include <rex/utility.h>

namespace rex::kernel {

/**
 * faster_loading (off by default, EXPERIMENTAL): finds loads from the disk read
 * rate and, only while a load runs, briefly runs the guest clock faster when
 *   - the game mostly waits on its own timers (idle_boost), or
 *   - no frame is presented for a while (stall_boost),
 * so guest-time waits and timeouts end sooner. A small monitor thread and
 * per-read/per-sleep bookkeeping run only while it is on.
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

  /**
   * @param idle_scalar The guest time scalar of the idle boost, 1 for off.
   * @param stall_scalar The guest time scalar of the stall boost, 1 for off.
   */
  LoadBoostPolicy(f64 idle_scalar, f64 stall_scalar)
      : idle_scalar_(idle_scalar), stall_scalar_(stall_scalar) {}

  /** Takes a sample, at most kWindow after the one before, and returns the guest time scalar. */
  f64 Update(const Sample& sample);

  static constexpr std::chrono::milliseconds kWindow{250};

 private:
  enum class Boost : u8 { kNone, kIdle, kStall };

  void UpdateWindow(const Sample& sample);
  void StartBoost(Boost boost, f64 scalar, TimePoint now);
  void EndBoost(const char* reason, TimePoint now);

  f64 idle_scalar_;
  f64 stall_scalar_;

  Boost boost_ = Boost::kNone;
  f64 scalar_ = 1.0;
  TimePoint boost_since_;

  bool started_ = false;
  Sample window_;               /**< The sample that ended the last window. */
  std::array<u64, 4> recent_{}; /**< Bytes read in the last 4 windows, a ring. */
  size_t next_recent_ = 0;
  u32 idle_hits_ = 0;

  /**
   * A load starts when 20 MiB are read within one second and ends after 5 seconds
   * without reads. While a load runs it keeps the "load session" open, which is
   * what lets the boosts act (they never run outside a load).
   */
  bool loading_ = false;
  TimePoint load_start_{};
  TimePoint last_read_;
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
   * Starts the sampling thread.
   *
   * @param idle_thread The name the title gives the thread whose sleep the idle boost watches.
   */
  LoadBoost(f64 idle_scalar, f64 stall_scalar, std::string idle_thread);

  /** Stops the thread and returns the guest clock to normal speed. */
  ~LoadBoost();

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
  void Run(const std::stop_token& stop);

  using Ticks = std::chrono::steady_clock::rep;

  LoadBoostPolicy policy_;
  std::string idle_thread_;
  std::atomic<u32> idle_thread_id_{0};
  std::atomic<u64> read_bytes_{0};
  std::atomic<Ticks> slept_{0};
  std::atomic<Ticks> last_swap_{0};
  std::jthread thread_;
};

}  // namespace rex::kernel

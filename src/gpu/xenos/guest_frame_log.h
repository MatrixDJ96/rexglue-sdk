/**
 * @file        gpu/xenos/guest_frame_log.h
 * @brief       The [guest-fps] summary of the log (gpu.xenos.log_guest_fps).
 *
 * @license     BSD 3-Clause License
 *              See LICENSE file in the project root for full license text.
 */

#pragma once

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <format>
#include <iterator>
#include <string>
#include <string_view>

#include <rex/types.h>

#include "gpu/xenos/frame_events.h"

namespace rex::gpu {

/** Points where the command processor blocks until the GPU or a pipeline is done. */
enum class GPUSyncKind : u8 {
  kMemexportReadback,
  kResolveReadback,
  kPipelineWait,
  kFrameSync,
  kCount,
};

/** Sums up the guest frames of 5 seconds into one line. Command processor thread only. */
class GuestFrameLog {
 public:
  using Clock = std::chrono::steady_clock;
  static constexpr Clock::duration kWindow = std::chrono::seconds(5);
  static constexpr Clock::duration kSlowFrame = std::chrono::microseconds(33334);

  bool IsActive() const { return active_; }
  void Stop() { active_ = false; }
  /** Begins the first window. */
  void Start(Clock::time_point now, const FrameEventTotals& events, u64 presents) {
    active_ = true;
    last_swap_ = now;
    events_last_ = events;
    BeginWindow(now, presents);
  }

  /**
   * Adds the frame that ends now.
   *
   * @return True when the window is over, so TakeLine must be called.
   */
  bool AddFrame(Clock::time_point now, const FrameEventTotals& events) {
    const Clock::duration frame = now - last_swap_;
    last_swap_ = now;
    ++frames_;
    if (frame > worst_) {
      worst_ = frame;
      for (size_t i = 0; i < events.size(); ++i) {
        worst_events_[i] = events[i] - events_last_[i];
      }
    }
    events_last_ = events;
    slow_frames_ += frame > kSlowFrame;
    return now - window_start_ >= kWindow;
  }

  u32 GetFrames() const { return frames_; }
  f64 GetSeconds() const { return std::chrono::duration<f64>(last_swap_ - window_start_).count(); }

  /**
   * Returns the summary of the window and begins the next one.
   *
   * @param presents Host presents since launch.
   * @param gpu_time The GPU time part of the line, or empty.
   */
  std::string TakeLine(u64 presents, std::string_view gpu_time) {
    using Milliseconds = std::chrono::duration<f64, std::milli>;
    static constexpr const char* kSyncNames[] = {"memexport readback", "resolve readback",
                                                 "pipeline wait", "frame sync"};
    static_assert(std::size(kSyncNames) == static_cast<size_t>(GPUSyncKind::kCount));
    std::string syncs;
    for (size_t i = 0; i < std::size(kSyncNames); ++i) {
      if (sync_count_[i]) {
        syncs += std::format("{}{} {} ({:.1f} ms)", syncs.empty() ? "" : ", ", kSyncNames[i],
                             sync_count_[i], Milliseconds(sync_time_[i]).count());
      }
    }
    const f64 seconds = GetSeconds();
    std::string line = std::format(
        "{:.1f} fps over {:.1f} s, slowest frame {:.1f} ms ({} texture loads, {} KB uploaded, "
        "{} shaders translated, {} pipelines created), {} of {} frames over 33 ms; host "
        "presented {:.1f}/s{}; GPU waits: {}",
        frames_ / seconds, seconds, Milliseconds(worst_).count(), worst_events_[0],
        worst_events_[1] / 1024, worst_events_[2], worst_events_[3], slow_frames_, frames_,
        static_cast<f64>(presents - presents_) / seconds, gpu_time, syncs.empty() ? "none" : syncs);
    BeginWindow(last_swap_, presents);
    return line;
  }

  /** The start of a wait for NoteSync. Reads no clock while the log is off. */
  Clock::time_point GetSyncStart() const { return active_ ? Clock::now() : Clock::time_point{}; }
  void NoteSync(GPUSyncKind kind, Clock::time_point start) {
    if (active_) {
      ++sync_count_[static_cast<size_t>(kind)];
      sync_time_[static_cast<size_t>(kind)] += Clock::now() - start;
    }
  }

 private:
  void BeginWindow(Clock::time_point now, u64 presents) {
    window_start_ = now;
    presents_ = presents;
    frames_ = 0;
    slow_frames_ = 0;
    worst_ = {};
    worst_events_ = {};
    sync_count_ = {};
    sync_time_ = {};
  }

  bool active_ = false;
  Clock::time_point window_start_;
  Clock::time_point last_swap_;
  u64 presents_ = 0;
  u32 frames_ = 0;
  u32 slow_frames_ = 0;
  Clock::duration worst_{};
  /** Totals at the last swap, and what the slowest frame of the window did. */
  FrameEventTotals events_last_{};
  FrameEventTotals worst_events_{};
  std::array<u32, static_cast<size_t>(GPUSyncKind::kCount)> sync_count_{};
  std::array<Clock::duration, static_cast<size_t>(GPUSyncKind::kCount)> sync_time_{};
};

}  // namespace rex::gpu

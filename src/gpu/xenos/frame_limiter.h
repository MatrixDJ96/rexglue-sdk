/**
 * @file        gpu/xenos/frame_limiter.h
 *
 * @copyright   Copyright (c) 2026 Tom Clay <tomc@tctechstuff.com>
 *              All rights reserved.
 *
 * @license     BSD 3-Clause License
 *              See LICENSE file in the project root for full license text.
 */

#pragma once

#include <chrono>
#include <memory>

#include <rex/platform.h>
#include <rex/types.h>

namespace rex::gpu {

/**
 * Single-thread host swap limiter (each instance is used by one thread only). It neither changes
 * the guest clock nor advertises a different video mode. Late frames reset the schedule, not burst.
 */
class FrameLimiter {
 public:
  FrameLimiter();  // Out of line: VblankClock is incomplete here.
  ~FrameLimiter();
  FrameLimiter(const FrameLimiter&) = delete;
  FrameLimiter& operator=(const FrameLimiter&) = delete;

  /**
   * Waits until the next swap is due.
   *
   * @param frames_per_second The limit, 0 for none. A value above 0 and below 1 counts as 1, so
   *        that a shutdown never waits longer than a second.
   * @param vblank_sync Instead of the software clock, wait for the display's next real vertical
   *        blank (Windows: IDXGIOutput::WaitForVBlank on the monitor showing the game window), so
   *        swaps stay phase-locked to the refresh instead of drifting against it. A frame that
   *        arrives after a vblank it hasn't waited for goes through at once, so there is at most
   *        one swap per refresh (or per N refreshes when frames_per_second is 1/N of the refresh
   *        rate). Falls back to the software clock when no output can be waited on, and always on
   *        non-Windows platforms.
   * @param vblank_offset_ms Release the swap this long after the vblank.
   * @param vsync Also pace on the vblank (at most one swap per refresh when frames_per_second is
   *        0), but only where the vblank can honour the limit exactly (the refresh rate or 1/N of
   *        it); otherwise the software clock keeps applying frames_per_second as before.
   */
  void Pace(f64 frames_per_second, bool vblank_sync = false, i32 vblank_offset_ms = 0,
            bool vsync = false);

 private:
  using Clock = std::chrono::steady_clock;
  /**
   * Returns false if vblank sync isn't available (the caller then falls back).
   *
   * @param exact_only Also return false, without waiting, when frames_per_second isn't the refresh
   *        rate or 1/N of it. 0 frames_per_second means one swap per refresh.
   */
  bool PaceToVblank(f64 frames_per_second, i32 offset_ms, bool exact_only);
#if REX_PLATFORM_WIN32
  class VblankClock;
  std::unique_ptr<VblankClock> vblank_clock_;
  bool vblank_clock_failed_ = false;
  u64 vblank_seen_ = 0; /**< Vblank count the last swap went through on. */
#endif
  Clock::time_point next_frame_;
};

}  // namespace rex::gpu

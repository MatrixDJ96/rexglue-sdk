/**
 * @file        gpu/frame_schedule.h
 * @brief       The fixed schedule of a frame rate limit
 *
 * @copyright   Copyright (c) 2026 Tom Clay <tomc@tctechstuff.com>
 *              All rights reserved.
 *
 * @license     BSD 3-Clause License
 *              See LICENSE file in the project root for full license text.
 */

#pragma once

#include <chrono>

#include <rex/types.h>

namespace rex::gpu {

/**
 * Returns when the next frame of a frame rate limit is due.
 *
 * Late frames reset the schedule, not burst. Advances by the period, not to the wake time, so
 * timer overshoot doesn't add up into a lower rate. Only a whole period late resets the schedule.
 *
 * @param previous When the previous frame was due.
 * @param frames_per_second The limit, above 0.
 * @param now The current time.
 */
inline std::chrono::steady_clock::time_point GetNextFrameTime(
    std::chrono::steady_clock::time_point previous, f64 frames_per_second,
    std::chrono::steady_clock::time_point now) {
  const auto period = std::chrono::duration_cast<std::chrono::steady_clock::duration>(
      std::chrono::duration<f64>(1.0 / frames_per_second));
  const auto next = previous + period;
  return next + period < now ? now : next;
}

}  // namespace rex::gpu

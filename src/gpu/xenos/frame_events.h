/**
 * @file        gpu/xenos/frame_events.h
 *
 * @license     BSD 3-Clause License
 *              See LICENSE file in the project root for full license text.
 */

#pragma once

#include <atomic>

#include <rex/types.h>

namespace rex::gpu {

/**
 * Running totals of host work that can make a single frame much slower than the frames around it,
 * for the rows of the frame recorder. Unlike the perf counters they exist in Release too. Pipelines
 * can be created on worker threads, hence atomics (all updates are relaxed, and they are rare
 * events compared to draws).
 */
struct FrameEvents {
  std::atomic<u64> texture_loads{0};
  std::atomic<u64> upload_bytes{0}; /**< Guest memory copied to the GPU buffer. */
  std::atomic<u64> shader_translations{0};
  std::atomic<u64> pipelines_created{0};
};

/** One per driver library, which links the shared Xenos code statically. */
inline FrameEvents g_frame_events;

inline void CountFrameEvent(std::atomic<u64>& counter, u64 amount = 1) {
  counter.fetch_add(amount, std::memory_order_relaxed);
}

}  // namespace rex::gpu

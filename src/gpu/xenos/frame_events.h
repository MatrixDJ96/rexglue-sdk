/**
 * @file        gpu/xenos/frame_events.h
 *
 * @license     BSD 3-Clause License
 *              See LICENSE file in the project root for full license text.
 */

#pragma once

#include <array>
#include <atomic>

#include <rex/types.h>

namespace rex::gpu {

/**
 * Running totals of host work that can make a single frame much slower than the frames around it,
 * for the rows of the frame recorder and the [guest-fps] lines. Unlike the perf counters they exist
 * in Release too. Pipelines can be created on worker threads, hence atomics (all updates are
 * relaxed, and they are rare events compared to draws).
 */
struct FrameEvents {
  std::atomic<u64> texture_loads{0};
  std::atomic<u64> upload_bytes{0}; /**< Guest memory copied to the GPU buffer. */
  std::atomic<u64> shader_translations{0};
  std::atomic<u64> pipelines_created{0};

  // For the [host-perf] lines, counted where the driver of Linux does the work.

  /** Uploads and texture loads left out because the data was unchanged. */
  std::atomic<u64> upload_bytes_skipped{0};
  std::atomic<u64> texture_loads_skipped{0};
  std::atomic<u64> texture_loads_gpu_written{0};
  /** Ownership transfers between render targets, the EDRAM tiles of them, and those to depth. */
  std::atomic<u64> rt_transfers{0};
  std::atomic<u64> rt_transfer_tiles{0};
  std::atomic<u64> rt_transfers_to_depth{0};
  std::atomic<u64> rt_transfers_skipped{0};
  std::atomic<u64> resolves{0};
  std::atomic<u64> resolve_dump_tiles{0};
  std::atomic<u64> resolve_clears{0};
  /** Resolves copied straight into textures, and those of them that skipped guest memory. */
  std::atomic<u64> resolves_direct{0};
  std::atomic<u64> resolves_direct_memory_skipped{0};
  std::atomic<u64> clears_forwarded{0};
  std::atomic<u64> tile_draws_merged{0};
  /** Memexport draws whose output the CPU computed, by whether the GPU ran them anyway. */
  std::atomic<u64> memexport_draws_skipped{0};
  std::atomic<u64> memexport_draws_cpu_kept{0};
  std::atomic<u64> draw_failures{0};
  std::atomic<u64> missing_textures{0};
  std::atomic<u64> occlusion_begun{0};
  std::atomic<u64> occlusion_measured{0};
  std::atomic<u64> occlusion_zero{0};
  std::atomic<u64> occlusion_reported_visible{0};
  std::atomic<u64> occlusion_split{0};
  std::atomic<u64> occlusion_unpaired{0};

  /** Set while those lines are written, for the counts that cost a search. */
  bool is_host_perf_logged = false;
};

/** One per driver library, which links the shared Xenos code statically. */
inline FrameEvents g_frame_events;

/** Texture loads, bytes uploaded, shader translations and pipelines created. */
using FrameEventTotals = std::array<u64, 4>;

inline FrameEventTotals GetFrameEventTotals() {
  return {g_frame_events.texture_loads.load(std::memory_order_relaxed),
          g_frame_events.upload_bytes.load(std::memory_order_relaxed),
          g_frame_events.shader_translations.load(std::memory_order_relaxed),
          g_frame_events.pipelines_created.load(std::memory_order_relaxed)};
}

inline void CountFrameEvent(std::atomic<u64>& counter, u64 amount = 1) {
  counter.fetch_add(amount, std::memory_order_relaxed);
}

}  // namespace rex::gpu

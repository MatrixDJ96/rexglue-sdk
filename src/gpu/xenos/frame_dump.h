/**
 * @file        gpu/xenos/frame_dump.h
 * @brief       What single guest frames do with render targets, in frame_dump.txt
 *              (gpu.xenos.log_frame_dump).
 *
 * @license     BSD 3-Clause License
 *              See LICENSE file in the project root for full license text.
 */

#pragma once

#include <chrono>
#include <cstddef>
#include <string>

#include <rex/types.h>

namespace rex::gpu {

namespace draw_state {
struct ResolveRequest;
}  // namespace draw_state

/**
 * Records the render target events of a frame every 20 seconds, with the draws between them summed
 * up, for working out which parts of the EDRAM emulation a frame needs. Command processor thread
 * only.
 */
class FrameDump {
 public:
  using Clock = std::chrono::steady_clock;

  struct Draw {
    u32 window_offset = 0;
    u32 scissor_tl = 0;
    u32 scissor_br = 0;
    u64 bin_select = 0;
    u64 bin_mask = 0;
    u64 vertex_shader_hash = 0;
    u64 pixel_shader_hash = 0;
    u32 vertices = 0;
    bool is_tessellated = false;
    bool is_memexport = false;
  };

  /** Totals of the frame. */
  struct Totals {
    u32 draws = 0;
    u32 tile_draws_merged = 0;
    u32 transfers = 0;
    u32 transfers_skipped = 0;
    u32 clears_forwarded = 0;
    u32 resolves = 0;
    u32 direct_resolves = 0;
    u32 texture_loads = 0; /**< Of data the GPU wrote. */
    u32 draw_failures = 0;
    u32 missing_textures = 0;
  };

  /** Whether the current frame is recorded. Checked before anything is formatted. */
  bool IsActive() const { return active_; }
  /** Frames written since launch. */
  u32 GetCaptureCount() const { return captures_; }

  void AddDraw(const Draw& draw);
  /** Adds the line of an event other than a draw, which ends the current run of draws. */
  void AddEvent(const std::string& line);
  void AddResolve(const draw_state::ResolveRequest& resolve);
  void AddDirectResolve(size_t texture_count, bool is_memory_written, bool are_others_outdated);

  /** Writes out a recorded frame and decides whether to record the next one. */
  void OnSwap(Clock::time_point now, bool enabled);

  /** Starts recording a frame. */
  void Begin();
  /** Stops recording and returns the lines, with the totals first. */
  std::string End(const std::string& time);

  Totals totals;

 private:
  void FlushRun();

  bool active_ = false;
  u32 captures_ = 0;
  Clock::time_point next_capture_;
  std::string text_;
  /** The draws since the last event, described by the first of them. */
  u32 run_draws_ = 0;
  u64 run_vertices_ = 0;
  u32 run_tessellated_ = 0;
  u32 run_memexport_ = 0;
  u32 run_scissor_changes_ = 0;
  Draw run_first_;
  Draw run_last_;
};

/** One per driver library, which links the shared Xenos code statically. */
inline FrameDump g_frame_dump;

}  // namespace rex::gpu

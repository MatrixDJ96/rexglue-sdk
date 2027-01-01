/**
 * @file        gpu/xenos/tile_merge.h
 * @brief       Drawing a frame that a title renders in two EDRAM tiles only once
 *
 * @license     BSD 3-Clause License
 *              See LICENSE file in the project root for full license text.
 */

#pragma once

#include <optional>
#include <utility>

#include <rex/types.h>
#include <rex/xenos/register.h>
#include "gpu/xenos/draw_state.h"
#include "gpu/xenos/xenos_export.h"

namespace rex::gpu {

/**
 * Merging of the tiles of a frame rendered in two tiles (predicated tiling:
 * the color and depth buffers of the frame don't fit EDRAM together, so the
 * game draws the scene once for the upper rows and once more, with a window
 * offset, for the rest - edram_merge_tiles). Once a frame has shown the
 * layout, the draws of the first tile are rasterized down to the bottom of
 * the frame, into rows of the host render targets that EDRAM has no room
 * for, the draws of the second tile are dropped, and the second tile's
 * resolve reads those rows.
 */
class REX_GPU_XENOS_API TileMerge {
 public:
  enum class DrawAction : u8 {
    kNone,
    /** Draw with the scissor extended down to scissor_bottom. */
    kExtendScissor,
    /** The draw was already done in the first tile. */
    kSkip,
    /**
     * A draw of the second tile that was not part of the first (the game
     * gives some draws, such as terrain patches, to one tile only): draw it
     * without the window offset, so it lands in the rows below the first
     * tile's as well.
     */
    kDrawWithoutWindowOffset,
  };
  struct Draw {
    DrawAction action = DrawAction::kNone;
    u32 scissor_bottom = 0;
  };

  /**
   * Decides what to do with a draw that rasterizes and does not export memory.
   *
   * @param frame Number of the frame, above 0.
   * @param bin_select The bins being drawn, from PM4_SET_BIN_SELECT.
   * @param bin_mask The bins the draw is in, from PM4_SET_BIN_MASK.
   * @param max_height Height of the host render targets of the surface in pixels.
   */
  Draw GetDraw(const xenos::RegisterFile& regs, u64 frame, u64 bin_select, u64 bin_mask,
               u32 max_height);

  /**
   * The resolves of a frame whose two tiles were merged: whether this is that of the second tile,
   * whose rows are below the first tile's in the host color render target (GetRowOffset pixels
   * down), not at the top of EDRAM. Called once for every resolve of the frame.
   */
  bool IsSecondTileResolve(const xenos::RegisterFile& regs, u64 frame,
                           const draw_state::ResolveRequest& resolve_info);
  u32 GetRowOffset() const { return first_tile_height_; }

  /** Ends the merged frame, after the resolve of the second tile. */
  void Finish() { merged_frame_ = 0; }

  /**
   * Moves the source of an EDRAM dump down. The dump shader writes EDRAM tile first, modulo the
   * EDRAM size, from render target tile first - base.
   *
   * @return The first tile and the base to pass to the shader for the same EDRAM tile and a source
   * shift_tiles further, or nullopt when the shader cannot address it.
   */
  static std::optional<std::pair<u32, u32>> ShiftDumpSource(u32 first_tile, u32 base_tiles,
                                                            u32 shift_tiles);

 private:
  /**
   * What identifies the surfaces of the tiles in the current registers: pitch
   * and sample count, and the EDRAM base and host render target format of
   * color 0 and of depth. Not the raw register values: the game switches
   * between variants of a format that share one host render target within a
   * tile (2:10:10:10 float and its blendable 16:16:16:16 form in Fable II).
   */
  static void GetTileMergeLayout(const xenos::RegisterFile& regs, u32& surface_out, u32& color_out,
                                 u32& depth_out);

  /** The layout seen in an earlier frame. */
  bool learned_ = false;
  u32 surface_info_ = 0;
  u32 color_info_ = 0;
  u32 depth_info_ = 0;
  u32 first_tile_height_ = 0;
  u32 frame_height_ = 0;
  /** The frame in which the first tile's draws were extended (0 if none). */
  u64 merged_frame_ = 0;
  /** All bin selections of the extended draws. */
  u64 first_tile_bin_selects_ = 0;
  bool first_tile_resolved_ = false;
};

}  // namespace rex::gpu

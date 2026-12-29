/**
 * @file        gpu/xenos/tile_merge.cpp
 *
 * @license     BSD 3-Clause License
 *              See LICENSE file in the project root for full license text.
 */

#include "gpu/xenos/tile_merge.h"

#include <rex/xenos/format.h>
#include <rex/xenos/state.h>

namespace rex::gpu {

void TileMerge::GetTileMergeLayout(const xenos::RegisterFile& regs, u32& surface_out,
                                   u32& color_out, u32& depth_out) {
  const auto surface_info = regs.Get<xenos::reg::RB_SURFACE_INFO>();
  surface_out = static_cast<u32>(surface_info.surface_pitch) |
                (static_cast<u32>(surface_info.msaa_samples) << 16);
  const auto color_info =
      regs.Get<xenos::reg::RB_COLOR_INFO>(xenos::reg::RB_COLOR_INFO::kRTRegisterIndices[0]);
  color_out = static_cast<u32>(color_info.color_base) |
              (static_cast<u32>(xenos::GetStorageColorFormat(color_info.color_format)) << 16);
  const auto depth_info = regs.Get<xenos::reg::RB_DEPTH_INFO>();
  depth_out =
      static_cast<u32>(depth_info.depth_base) | (static_cast<u32>(depth_info.depth_format) << 16);
}

TileMerge::Draw TileMerge::GetDraw(const xenos::RegisterFile& regs, u64 frame, u64 bin_select,
                                   u64 bin_mask, u32 max_height) {
  const xenos::EDRAMMode edram_mode = regs.Get<xenos::reg::RB_MODECONTROL>().edram_mode;
  if (edram_mode != xenos::EDRAMMode::kColorDepth && edram_mode != xenos::EDRAMMode::kDepthOnly) {
    return {};
  }
  // Depth-only draws (a depth pass within a tile) don't use color 0, so its
  // register may hold anything.
  const bool depth_only = edram_mode == xenos::EDRAMMode::kDepthOnly;
  const auto scissor_tl = regs.Get<xenos::reg::PA_SC_WINDOW_SCISSOR_TL>();
  const auto scissor_br = regs.Get<xenos::reg::PA_SC_WINDOW_SCISSOR_BR>();
  const auto window_offset = regs.Get<xenos::reg::PA_SC_WINDOW_OFFSET>();
  if (scissor_tl.window_offset_disable || scissor_tl.tl_x || window_offset.window_x_offset) {
    return {};
  }
  u32 surface_info, color_info, depth_info;
  GetTileMergeLayout(regs, surface_info, color_info, depth_info);
  // Bit 31 is not a bin.
  constexpr u64 kBins = 0x7FFFFFFF;

  if (window_offset.window_y_offset < 0) {
    // The second tile: the rows from -window_y_offset down, drawn at the top
    // of EDRAM.
    const auto first_tile_height = static_cast<u32>(-window_offset.window_y_offset);
    if (scissor_tl.tl_y != first_tile_height || scissor_br.br_y <= first_tile_height) {
      return {};
    }
    const bool same = learned_ && surface_info_ == surface_info &&
                      (depth_only || color_info_ == color_info) && depth_info_ == depth_info &&
                      first_tile_height_ == first_tile_height && frame_height_ == scissor_br.br_y;
    if (!same && depth_only) {
      // Learn the layout from draws with color only.
      return {};
    }
    if (!same) {
      if (learned_ && surface_info_ == surface_info && color_info_ == color_info &&
          depth_info_ == depth_info && first_tile_height_ == first_tile_height &&
          scissor_br.br_y < frame_height_) {
        // A draw with a scissor of its own ending above the bottom of the
        // frame - not a different layout.
        return {};
      }
      if (merged_frame_ == frame) {
        // Not while a merged frame is being drawn: the second tile's resolve
        // still has to read the merged rows.
        return {};
      }
      if (scissor_br.br_y > max_height) {
        // The host render targets have no room for the merged rows.
        return {};
      }
      // Use the layout from the next frame on.
      learned_ = true;
      surface_info_ = surface_info;
      color_info_ = color_info;
      depth_info_ = depth_info;
      first_tile_height_ = first_tile_height;
      frame_height_ = scissor_br.br_y;
      merged_frame_ = 0;
      return {};
    }
    if (merged_frame_ != frame) {
      return {};
    }
    return {(bin_mask & first_tile_bin_selects_ & kBins) ? DrawAction::kSkip
                                                         : DrawAction::kDrawWithoutWindowOffset,
            0};
  }

  if (!learned_ || window_offset.window_y_offset || scissor_tl.tl_y ||
      scissor_br.br_y != first_tile_height_ || surface_info_ != surface_info ||
      (!depth_only && color_info_ != color_info) || depth_info_ != depth_info) {
    return {};
  }
  // The first tile, clipped at its bottom edge.
  if (merged_frame_ != frame) {
    merged_frame_ = frame;
    first_tile_bin_selects_ = 0;
    first_tile_resolved_ = false;
  }
  first_tile_bin_selects_ |= bin_select;
  return {DrawAction::kExtendScissor, frame_height_};
}

bool TileMerge::IsSecondTileResolve(const xenos::RegisterFile& regs, u64 frame,
                                    const draw_state::ResolveRequest& resolve_info) {
  if (!merged_frame_ || !resolve_info.copy_dest_extent_length || merged_frame_ != frame) {
    return false;
  }
  const u32 resolve_height = resolve_info.height_div_8 << xenos::kResolveAlignmentPixelsLog2;
  const auto surface_info = regs.Get<xenos::reg::RB_SURFACE_INFO>();
  const u32 tile_height_pixels =
      xenos::kEDRAMTileHeightSamples >>
      static_cast<u32>(surface_info.msaa_samples >= xenos::MSAASamples::k2X);
  const u32 second_tile_height = frame_height_ - first_tile_height_;
  u32 layout_surface, layout_color, layout_depth;
  GetTileMergeLayout(regs, layout_surface, layout_color, layout_depth);
  if (resolve_info.IsCopyingDepth() || resolve_info.rb_copy_control.copy_src_select ||
      layout_surface != surface_info_ || layout_color != color_info_ ||
      resolve_info.coordinate_info.edram_offset_y_div_8) {
    return false;
  }
  if (!first_tile_resolved_) {
    if (resolve_height == first_tile_height_) {
      first_tile_resolved_ = true;
    }
    return false;
  }
  return resolve_height >= second_tile_height &&
         resolve_height < second_tile_height + xenos::kResolveAlignmentPixels &&
         !(first_tile_height_ % tile_height_pixels);
}

std::optional<std::pair<u32, u32>> TileMerge::ShiftDumpSource(u32 first_tile, u32 base_tiles,
                                                              u32 shift_tiles) {
  const i32 source_tile = static_cast<i32>(first_tile + shift_tiles) - static_cast<i32>(base_tiles);
  // The first tile has a bit more than the EDRAM size, and the base none.
  for (u32 first = first_tile % xenos::kEDRAMTileCount; first < 2 * xenos::kEDRAMTileCount;
       first += xenos::kEDRAMTileCount) {
    const i32 base = static_cast<i32>(first) - source_tile;
    if (base >= 0 && base < static_cast<i32>(xenos::kEDRAMTileCount)) {
      return std::pair(first, static_cast<u32>(base));
    }
  }
  return std::nullopt;
}

}  // namespace rex::gpu

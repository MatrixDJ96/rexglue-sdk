/**
 * @file        gpu/xenos/pipeline/render_target/stencil_bits.h
 * @brief       Stencil bits that can be set in the EDRAM tiles of a depth render target
 *
 * @copyright   Copyright (c) 2026 Tom Clay <tomc@tctechstuff.com>
 *              All rights reserved.
 *
 * @license     BSD 3-Clause License
 *              See LICENSE file in the project root for full license text.
 */

#pragma once

#include <algorithm>
#include <array>
#include <utility>

#include <rex/types.h>
#include <rex/xenos/register.h>
#include <rex/xenos/state.h>

namespace rex::gpu {

/**
 * The stencil bits that can be set in each EDRAM tile of a render target. A bit is reported clear
 * only when no pixel of the tile has it, so a copy of the stencil can leave it out.
 */
class StencilBits {
 public:
  /** Returns the bits that can be set in a range of tiles. */
  u8 Get(u32 start_tiles, u32 end_tiles) const {
    u8 bits = 0;
    for (u32 i = start_tiles; i < end_tiles; ++i) {
      bits |= tiles_[i];
    }
    return bits;
  }

  /** Notes that any pixel may have received the bits. */
  void Add(u8 bits) {
    if ((added_ & bits) == bits) {
      return;
    }
    added_ |= bits;
    for (u8& tile : tiles_) {
      tile |= bits;
    }
  }

  /** Notes that a range of tiles was replaced, with pixels that have no other bits. */
  void Replace(u32 start_tiles, u32 end_tiles, u8 bits) {
    std::fill(tiles_.begin() + start_tiles, tiles_.begin() + end_tiles, bits);
    added_ &= bits;
  }

  /** Notes that a range of tiles was copied from another render target. */
  void Copy(const StencilBits& source, u32 start_tiles, u32 end_tiles) {
    std::copy(source.tiles_.begin() + start_tiles, source.tiles_.begin() + end_tiles,
              tiles_.begin() + start_tiles);
    added_ = 0;
  }

 private:
  std::array<u8, xenos::kEDRAMTileCount> tiles_{};
  /** Bits known to be noted in every tile. */
  u8 added_ = 0;
};

/** Returns the stencil bits that a draw can set. */
inline u8 GetStencilBitsSetByDraw(xenos::reg::RB_DEPTHCONTROL depth_control,
                                  xenos::reg::RB_STENCILREFMASK front,
                                  xenos::reg::RB_STENCILREFMASK back) {
  if (!depth_control.stencil_enable) {
    return 0;
  }
  // Hosts without separate references may use those of one face for both.
  u32 replaced = front.stencilref & front.stencilwritemask;
  u32 written = front.stencilwritemask;
  if (depth_control.backface_enable) {
    replaced |= back.stencilref & back.stencilwritemask;
    written |= back.stencilwritemask;
  }
  u32 bits = 0;
  const auto add = [&](xenos::StencilOp operation) {
    switch (operation) {
      case xenos::StencilOp::kKeep:
      case xenos::StencilOp::kZero:
        break;
      case xenos::StencilOp::kReplace:
        bits |= replaced;
        break;
      default:
        bits |= written;
        break;
    }
  };
  add(depth_control.stencilfail);
  add(depth_control.stencilzpass);
  add(depth_control.stencilzfail);
  if (depth_control.backface_enable) {
    add(depth_control.stencilfail_bf);
    add(depth_control.stencilzpass_bf);
    add(depth_control.stencilzfail_bf);
  }
  return static_cast<u8>(bits);
}

}  // namespace rex::gpu

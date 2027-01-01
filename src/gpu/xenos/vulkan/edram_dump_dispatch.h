/**
 * @file        gpu/xenos/vulkan/edram_dump_dispatch.h
 * @brief       Joins the compute dispatches that dump one render target rectangle to the EDRAM
 *              buffer (gpu.vulkan.batch_edram_dumps)
 *
 * @license     BSD 3-Clause License
 *              See LICENSE file in the project root for full license text.
 *
 * Adapted from NSA88's Fable II Vulkan work (himdo/Fable-2-Recomp#301).
 */

#pragma once

#include <rex/types.h>

namespace rex::gpu::vulkan {

/**
 * Joins the dispatches of a dump rectangle (a partial first row, full rows, a partial last row)
 * into one row of tiles. The dump shader finds a tile only by its index from the first tile of the
 * dispatch, y * pitch + x, so rows as long as the pitch are one run of consecutive tiles.
 *
 * @param dispatches The dispatches in order, with offset, width_tiles and height_tiles in tiles.
 * The first one becomes the joined row.
 * @param pitch_tiles The pitch that the dispatches were made with.
 * @param groups_x_per_tile The compute groups along X of one tile.
 * @param tile_count The EDRAM size in tiles. A run that ends past it is not joined.
 * @param max_groups_x The most groups along X of a dispatch. Vulkan guarantees 65535.
 * @return 1 when joined, or count with the dispatches unchanged.
 */
template <typename Dispatch>
u32 JoinEDRAMDumpDispatches(Dispatch* dispatches, u32 count, u32 pitch_tiles, u32 groups_x_per_tile,
                            u32 tile_count, u32 max_groups_x = 65535) {
  if (count < 2) {
    return count;
  }
  const u64 first_offset = dispatches[0].offset;
  u64 total_tiles = 0;
  for (u32 i = 0; i < count; ++i) {
    const Dispatch& dispatch = dispatches[i];
    if (dispatch.offset != first_offset + total_tiles ||
        (dispatch.height_tiles > 1 && dispatch.width_tiles != pitch_tiles)) {
      return count;
    }
    total_tiles += u64{dispatch.width_tiles} * dispatch.height_tiles;
  }
  if (first_offset + total_tiles > tile_count || total_tiles * groups_x_per_tile > max_groups_x) {
    return count;
  }
  dispatches[0].width_tiles = static_cast<u32>(total_tiles);
  dispatches[0].height_tiles = 1;
  return 1;
}

}  // namespace rex::gpu::vulkan

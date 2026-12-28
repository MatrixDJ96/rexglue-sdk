/**
 * @file        tests/unit/gpu/edram_dump_dispatch_test.cpp
 * @brief       Unit tests for joining EDRAM dump dispatches
 *              (gpu/xenos/vulkan/edram_dump_dispatch.h)
 *
 * @license     BSD 3-Clause License
 *              See LICENSE file in the project root for full license text.
 */

#include "rex_test.h"

#include <set>

#include <rex/types.h>

#include "gpu/xenos/vulkan/edram_dump_dispatch.h"

using rex::u32;
using rex::gpu::vulkan::JoinEDRAMDumpDispatches;

namespace {

// The fields of ResolveCopyDumpRectangle::Dispatch.
struct Dispatch {
  u32 offset;
  u32 width_tiles;
  u32 height_tiles;
};

constexpr u32 kPitch = 16;
constexpr u32 kGroupsXPerTile = 10;
constexpr u32 kTileCount = 2048;

// The tile indices (y * pitch + x from the first tile) a set of dispatches
// touches, as the dump shader computes them.
std::multiset<u32> Tiles(const Dispatch* dispatches, u32 count, u32 pitch) {
  std::multiset<u32> tiles;
  for (u32 i = 0; i < count; ++i) {
    for (u32 y = 0; y < dispatches[i].height_tiles; ++y) {
      for (u32 x = 0; x < dispatches[i].width_tiles; ++x) {
        tiles.insert(dispatches[i].offset + y * pitch + x);
      }
    }
  }
  return tiles;
}

}  // namespace

REX_TEST_CASE("JoinEDRAMDumpDispatches joins full rows into one row", "[gpu][vulkan][edram]") {
  SECTION("a partial first row, full rows and a partial last row") {
    // Rows 2 to 6 of pitch 16, starting at tile 5 of row 2, ending before 7.
    Dispatch dispatches[] = {
        {2 * kPitch + 5, kPitch - 5, 1}, {3 * kPitch, kPitch, 3}, {6 * kPitch, 7, 1}};
    const auto tiles_before = Tiles(dispatches, 3, kPitch);

    REQUIRE(JoinEDRAMDumpDispatches(dispatches, 3, kPitch, kGroupsXPerTile, kTileCount) == 1);
    CHECK(dispatches[0].offset == 2 * kPitch + 5);
    CHECK(dispatches[0].width_tiles == (kPitch - 5) + 3 * kPitch + 7);
    CHECK(dispatches[0].height_tiles == 1);
    CHECK(Tiles(dispatches, 1, kPitch) == tiles_before);
  }

  SECTION("a partial first row and a partial last row") {
    Dispatch dispatches[] = {{kPitch + 10, kPitch - 10, 1}, {2 * kPitch, 4, 1}};
    const auto tiles_before = Tiles(dispatches, 2, kPitch);

    REQUIRE(JoinEDRAMDumpDispatches(dispatches, 2, kPitch, kGroupsXPerTile, kTileCount) == 1);
    CHECK(Tiles(dispatches, 1, kPitch) == tiles_before);
  }
}

REX_TEST_CASE("JoinEDRAMDumpDispatches leaves what it can't join", "[gpu][vulkan][edram]") {
  SECTION("a single dispatch") {
    Dispatch dispatches[] = {{0, kPitch, 4}};
    CHECK(JoinEDRAMDumpDispatches(dispatches, 1, kPitch, kGroupsXPerTile, kTileCount) == 1);
    CHECK(dispatches[0].height_tiles == 4);
  }

  SECTION("rows shorter than the pitch, with gaps between them") {
    // Row length used 10 of pitch 16.
    Dispatch dispatches[] = {{kPitch + 3, 7, 1}, {2 * kPitch, 10, 2}, {4 * kPitch, 5, 1}};
    CHECK(JoinEDRAMDumpDispatches(dispatches, 3, kPitch, kGroupsXPerTile, kTileCount) == 3);
    CHECK(dispatches[0].width_tiles == 7);
    CHECK(dispatches[1].height_tiles == 2);
  }

  SECTION("several rows narrower than the pitch, even if the tile counts add up") {
    // Rows of 10 of pitch 16: tiles 0-9 and 16-25, then 20 tiles further.
    Dispatch dispatches[] = {{0, 10, 2}, {20, 4, 1}};
    CHECK(JoinEDRAMDumpDispatches(dispatches, 2, kPitch, kGroupsXPerTile, kTileCount) == 2);
    CHECK(dispatches[0].height_tiles == 2);
  }

  SECTION("a dispatch that doesn't start where the previous one ends") {
    Dispatch dispatches[] = {{kPitch + 10, kPitch - 10, 1}, {3 * kPitch, 4, 1}};
    CHECK(JoinEDRAMDumpDispatches(dispatches, 2, kPitch, kGroupsXPerTile, kTileCount) == 2);
  }

  SECTION("a run past the end of the EDRAM") {
    Dispatch dispatches[] = {{kTileCount - 4, 4, 1}, {kTileCount, 4, 1}};
    CHECK(JoinEDRAMDumpDispatches(dispatches, 2, kPitch, kGroupsXPerTile, kTileCount) == 2);
  }

  SECTION("more groups along X than one dispatch may have") {
    Dispatch dispatches[] = {{8, 8, 1}, {kPitch, kPitch, 2}};
    CHECK(JoinEDRAMDumpDispatches(dispatches, 2, kPitch, kGroupsXPerTile, kTileCount, 399) == 2);
    CHECK(JoinEDRAMDumpDispatches(dispatches, 2, kPitch, kGroupsXPerTile, kTileCount, 400) == 1);
  }
}

/**
 * @file        tests/unit/gpu/tile_merge_test.cpp
 * @brief       Merging of the draws of two EDRAM tiles.
 *
 * @license     BSD 3-Clause License
 *              See LICENSE file in the project root for full license text.
 */

#include "rex_test.h"

#include <memory>
#include <optional>
#include <utility>

#include <rex/types.h>
#include <rex/xenos/register.h>
#include <rex/xenos/state.h>

#include "gpu/xenos/draw_state.h"
#include "gpu/xenos/tile_merge.h"

namespace {

using rex::u32;
using rex::u64;
using rex::gpu::TileMerge;
using Action = TileMerge::DrawAction;
namespace xenos = rex::xenos;
namespace reg = rex::xenos::reg;

constexpr u32 kFirstTileHeight = 512;
constexpr u32 kFrameHeight = 720;
constexpr u64 kAllBins = 0x7FFFFFFF;

/** A 1280x720 frame with 2x MSAA in tiles of 512 and 208 rows. */
struct TiledFrame {
  TiledFrame() {
    reg::RB_SURFACE_INFO surface{};
    surface.surface_pitch = 1280;
    surface.msaa_samples = xenos::MSAASamples::k2X;
    regs[reg::RB_SURFACE_INFO::kRegisterIndex] = surface.value;
    SetMode(xenos::EDRAMMode::kColorDepth);
    SetColorFormat(xenos::ColorRenderTargetFormat::k_2_10_10_10_FLOAT);
  }

  void SetMode(xenos::EDRAMMode mode) {
    reg::RB_MODECONTROL control{};
    control.edram_mode = mode;
    regs[reg::RB_MODECONTROL::kRegisterIndex] = control.value;
  }
  void SetColorFormat(xenos::ColorRenderTargetFormat format) {
    reg::RB_COLOR_INFO color{};
    color.color_base = 1024;
    color.color_format = format;
    regs[reg::RB_COLOR_INFO::kRTRegisterIndices[0]] = color.value;
  }

  TileMerge::Draw Draw(u32 top, u32 bottom, u64 bin_select, u64 bin_mask) {
    reg::PA_SC_WINDOW_SCISSOR_TL tl{};
    tl.tl_y = top;
    regs[reg::PA_SC_WINDOW_SCISSOR_TL::kRegisterIndex] = tl.value;
    reg::PA_SC_WINDOW_SCISSOR_BR br{};
    br.br_x = 1280;
    br.br_y = bottom;
    regs[reg::PA_SC_WINDOW_SCISSOR_BR::kRegisterIndex] = br.value;
    reg::PA_SC_WINDOW_OFFSET offset{};
    offset.window_y_offset = -static_cast<rex::i32>(top);
    regs[reg::PA_SC_WINDOW_OFFSET::kRegisterIndex] = offset.value;
    return merge.GetDraw(regs, frame, bin_select, bin_mask, max_height);
  }
  TileMerge::Draw DrawFirst(u64 bin_mask = kAllBins) {
    return Draw(0, kFirstTileHeight, 0b01, bin_mask);
  }
  TileMerge::Draw DrawSecond(u64 bin_mask = kAllBins) {
    return Draw(kFirstTileHeight, kFrameHeight, 0b10, bin_mask);
  }

  bool Resolve(u32 height) {
    rex::gpu::draw_state::ResolveRequest resolve{};
    resolve.copy_dest_extent_length = 4096;
    resolve.height_div_8 = height / 8;
    return merge.IsSecondTileResolve(regs, frame, resolve);
  }

  std::unique_ptr<xenos::RegisterFile> regs_owner = std::make_unique<xenos::RegisterFile>();
  xenos::RegisterFile& regs = *regs_owner;
  TileMerge merge;
  u64 frame = 1;
  u32 max_height = 1024;
};

}  // namespace

TEST_CASE("TileMerge merges two tiles from the second frame on", "[gpu]") {
  TiledFrame tiled;
  CHECK(tiled.DrawFirst().action == Action::kNone);
  CHECK(tiled.DrawSecond().action == Action::kNone);
  CHECK_FALSE(tiled.Resolve(kFirstTileHeight));
  CHECK_FALSE(tiled.Resolve(208));

  for (tiled.frame = 2; tiled.frame < 4; ++tiled.frame) {
    const TileMerge::Draw first = tiled.DrawFirst();
    CHECK(first.action == Action::kExtendScissor);
    CHECK(first.scissor_bottom == kFrameHeight);
    CHECK_FALSE(tiled.Resolve(kFirstTileHeight));
    CHECK(tiled.DrawSecond().action == Action::kSkip);
    // Only in the bin of the second tile, so the first did not draw it.
    CHECK(tiled.DrawSecond(0b10).action == Action::kDrawWithoutWindowOffset);
    CHECK(tiled.Resolve(208));
    CHECK(tiled.merge.GetRowOffset() == kFirstTileHeight);
    tiled.merge.Finish();
    CHECK_FALSE(tiled.Resolve(208));
  }
}

TEST_CASE("TileMerge ignores what does not belong to the tiles", "[gpu]") {
  TiledFrame tiled;
  tiled.DrawSecond();
  tiled.frame = 2;

  SECTION("a frame in one tile") {
    CHECK(tiled.Draw(0, kFrameHeight, 0b01, kAllBins).action == Action::kNone);
  }
  SECTION("another surface") {
    tiled.SetColorFormat(xenos::ColorRenderTargetFormat::k_8_8_8_8);
    CHECK(tiled.DrawFirst().action == Action::kNone);
  }
  SECTION("a second tile without a merged first") {
    CHECK(tiled.DrawSecond().action == Action::kNone);
  }
  SECTION("a smaller scissor in the second tile") {
    tiled.DrawFirst();
    CHECK(tiled.Draw(kFirstTileHeight, 600, 0b10, kAllBins).action == Action::kNone);
    CHECK(tiled.DrawSecond().action == Action::kSkip);
  }
  SECTION("a resolve of another height") {
    tiled.DrawFirst();
    CHECK_FALSE(tiled.Resolve(kFirstTileHeight));
    CHECK_FALSE(tiled.Resolve(64));
  }
}

TEST_CASE("TileMerge merges a depth pass and format variants with the tiles", "[gpu]") {
  TiledFrame tiled;
  tiled.DrawSecond();
  tiled.frame = 2;
  tiled.SetColorFormat(xenos::ColorRenderTargetFormat::k_2_10_10_10_FLOAT_AS_16_16_16_16);
  CHECK(tiled.DrawFirst().action == Action::kExtendScissor);
  tiled.SetMode(xenos::EDRAMMode::kDepthOnly);
  tiled.SetColorFormat(xenos::ColorRenderTargetFormat::k_8_8_8_8);
  CHECK(tiled.DrawFirst().action == Action::kExtendScissor);
  CHECK(tiled.DrawSecond().action == Action::kSkip);
}

TEST_CASE("TileMerge needs room for the frame in the render target", "[gpu]") {
  TiledFrame tiled;
  tiled.max_height = 704;
  tiled.DrawSecond();
  tiled.frame = 2;
  CHECK(tiled.DrawFirst().action == Action::kNone);
}

TEST_CASE("TileMerge shifts the source of a dump and not its destination", "[gpu]") {
  constexpr u32 kTiles = xenos::kEDRAMTileCount;
  for (u32 base : {0u, 1024u, 1536u}) {
    for (u32 first : {base, base + 500, base + 700}) {
      CAPTURE(base, first);
      const auto shifted = TileMerge::ShiftDumpSource(first, base, 1024);
      REQUIRE(shifted);
      CHECK(shifted->first % kTiles == first % kTiles);
      CHECK(shifted->first - shifted->second == first - base + 1024);
      CHECK(shifted->first < 2 * kTiles);
      CHECK(shifted->second < kTiles);
    }
  }
  CHECK_FALSE(TileMerge::ShiftDumpSource(0, 0, 2 * kTiles));
}

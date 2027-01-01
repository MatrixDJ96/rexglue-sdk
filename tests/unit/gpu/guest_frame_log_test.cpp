/**
 * @file        tests/unit/gpu/guest_frame_log_test.cpp
 * @brief       Unit tests for the [guest-fps] line (gpu/xenos/guest_frame_log.h,
 *              gpu/xenos/vulkan/gpu_time_breakdown.h)
 *
 * @license     BSD 3-Clause License
 *              See LICENSE file in the project root for full license text.
 */

#include "rex_test.h"

#include <algorithm>
#include <chrono>
#include <string>
#include <vector>

#include "gpu/xenos/guest_frame_log.h"
#include "gpu/xenos/vulkan/gpu_time_breakdown.h"

using rex::u32;
using rex::u64;
using rex::u8;
using rex::gpu::GPUSyncKind;
using rex::gpu::GuestFrameLog;
using rex::gpu::vulkan::GPUTimeBreakdown;
using rex::gpu::vulkan::GPUTimeCategory;
using rex::gpu::vulkan::GPUTimestampSlot;
using namespace std::chrono_literals;

REX_TEST_CASE("GuestFrameLog line", "[gpu][guest_frame_log]") {
  GuestFrameLog log;
  GuestFrameLog::Clock::time_point now{1h};
  // Nothing is noted while the log is off.
  CHECK(log.GetSyncStart() == GuestFrameLog::Clock::time_point{});
  log.NoteSync(GPUSyncKind::kFrameSync, {});

  // Totals from before the log was turned on don't count.
  log.Start(now, {100, 1 << 20, 10, 20}, 1000);
  for (int i = 0; i < 49; ++i) {
    now += 20ms;
    REQUIRE_FALSE(log.AddFrame(now, {100, 1 << 20, 10, 20}));
  }
  now += 40ms;
  REQUIRE_FALSE(log.AddFrame(now, {103, (1 << 20) + 5 * 1024 + 1, 11, 22}));
  for (int i = 0; i < 199; ++i) {
    now += 20ms;
    // The slowest frame keeps its own counts.
    REQUIRE(log.AddFrame(now, {200, 2 << 20, 20, 40}) == (i == 198));
  }
  CHECK(log.GetFrames() == 249);
  CHECK(log.TakeLine(1300, "; GPU") ==
        "49.8 fps over 5.0 s, slowest frame 40.0 ms (3 texture loads, 5 KB uploaded, 1 shaders "
        "translated, 2 pipelines created), 1 of 249 frames over 33 ms; host presented 60.0/s; GPU; "
        "GPU waits: none");

  // The next window begins from zero.
  now += 5s;
  REQUIRE(log.AddFrame(now, {200, 2 << 20, 20, 40}));
  log.NoteSync(GPUSyncKind::kPipelineWait, log.GetSyncStart());
  const std::string line = log.TakeLine(1300, "");
  CHECK(
      line.starts_with("0.2 fps over 5.0 s, slowest frame 5000.0 ms (0 texture loads, 0 KB "
                       "uploaded, 0 shaders translated, 0 pipelines created), 1 of 1 frames "
                       "over 33 ms; host presented 0.0/s; GPU waits: pipeline wait 1 ("));
}

REX_TEST_CASE("GPUTimeBreakdown report", "[gpu][vulkan][guest_frame_log]") {
  GPUTimestampSlot slot;
  slot.count = 4;
  slot.categories[0] = static_cast<u8>(GPUTimeCategory::kOther);
  slot.categories[1] = static_cast<u8>(GPUTimeCategory::kDraw);
  slot.categories[2] = static_cast<u8>(GPUTimeCategory::kUpload);
  slot.categories[3] = static_cast<u8>(GPUTimeCategory::kCount);
  GPUTimeBreakdown breakdown;
  // The 36-bit counter wraps during the draws.
  const std::vector<u64> ticks = {(u64{1} << 36) - 2000000, (u64{1} << 36) - 1000000, 3000000,
                                  4000000};
  breakdown.Add(slot, ticks.data(), 36, 2.0);
  // A step back is left out.
  const std::vector<u64> backwards = {10, 5, 5, 5};
  breakdown.Add(slot, backwards.data(), 64, 1.0);
  CHECK(breakdown.TakeReport(2) ==
        "; GPU work 6.0 ms per frame (other 1.0, draws 4.0, tessellated draws 0.0, memexport draws "
        "0.0, render target copies 0.0, resolve dumps 0.0, resolve copies 0.0, resolve clears 0.0, "
        "texture loads 0.0, uploads 1.0)");
  CHECK(breakdown.TakeReport(1).starts_with("; GPU work 0.0 ms per frame ("));
}

REX_TEST_CASE("GPUTimeBreakdown passes", "[gpu][vulkan][guest_frame_log]") {
  GPUTimeBreakdown breakdown;
  const GPUTimeBreakdown::Pass shadow{
      .surface_pitch = 1024, .samples_log2 = 0, .color_format = -1, .depth_format = 1};
  const GPUTimeBreakdown::Pass scene{
      .surface_pitch = 1280, .samples_log2 = 1, .color_format = 3, .depth_format = 0};
  GPUTimestampSlot slot;
  slot.count = 3;
  slot.categories[0] = static_cast<u8>(breakdown.AddPassDraw(shadow));
  slot.categories[1] = static_cast<u8>(breakdown.AddPassDraw(scene));
  CHECK(slot.categories[0] == static_cast<u8>(GPUTimeCategory::kFirstPass));
  CHECK(static_cast<u8>(breakdown.AddPassDraw(shadow)) == slot.categories[0]);
  const std::vector<u64> ticks = {0, 1000000, 3000000};
  breakdown.Add(slot, ticks.data(), 64, 1.0);
  const std::string report = breakdown.TakeReport(1);
  CHECK(report.starts_with("; GPU work 3.0 ms per frame (other 0.0, draws 3.0,"));
  CHECK(report.ends_with(
      ")\n         GPU draws by render targets (ms, draws per frame): [pitch 1280 2x c3 d0] 2.00 1 "
      "| [pitch 1024 1x d1] 1.00 2"));

  // More layouts than entries share the last one, and the report has the 12 most expensive.
  for (u32 pitch = 0; pitch < 100; ++pitch) {
    const u32 category = static_cast<u32>(breakdown.AddPassDraw({.surface_pitch = pitch}));
    CHECK(category == static_cast<u32>(GPUTimeCategory::kFirstPass) + std::min(pitch, 39u));
  }
  slot.count = 2;
  slot.categories[0] = static_cast<u8>(static_cast<u32>(GPUTimeCategory::kFirstPass) + 39);
  breakdown.Add(slot, ticks.data(), 64, 1.0);
  const std::string full = breakdown.TakeReport(1);
  CHECK(full.find("draws per frame): [all others] 1.00 61 | [pitch ") != std::string::npos);
  CHECK(std::ranges::count(full, '|') == 11);
}

/**
 * @file        tests/unit/gpu/frame_dump_test.cpp
 * @brief       Unit tests for the frame dump (gpu/xenos/frame_dump.h)
 *
 * @license     BSD 3-Clause License
 *              See LICENSE file in the project root for full license text.
 */

#include "rex_test.h"

#include <chrono>

#include "gpu/xenos/frame_dump.h"

using rex::gpu::FrameDump;
using namespace std::chrono_literals;

REX_TEST_CASE("FrameDump sums up the draws between events", "[gpu][frame_dump]") {
  FrameDump dump;
  dump.Begin();
  REQUIRE(dump.IsActive());
  FrameDump::Draw draw;
  // Offsets are signed 15-bit fields, here 0 and -720.
  draw.window_offset = 0x7D30u << 16;
  draw.scissor_br = (720 << 16) | 1280;
  draw.vertex_shader_hash = 0xAB;
  draw.vertices = 3;
  dump.AddDraw(draw);
  draw.vertex_shader_hash = 0xCD;
  draw.scissor_tl = 8;
  draw.is_tessellated = true;
  dump.AddDraw(draw);
  dump.AddEvent("bind");
  // Another tile is another run.
  draw.is_tessellated = false;
  dump.AddDraw(draw);
  draw.window_offset = 0;
  draw.is_memexport = true;
  dump.AddDraw(draw);
  dump.AddDirectResolve(2, false, true);

  CHECK(dump.End("12:34:56") ==
        "===== frame dump 1 at 12:34:56: 4 draws (+0 second-tile draws merged), 0 transfers (+0 "
        "skipped), 0 clears forwarded, 0 resolves (1 direct to texture), 0 texture loads of "
        "GPU-written data, 0 failed draws, 0 null-texture fetches =====\n"
        "    2 draws (6 vertices, 1 tessellated), window offset 0,-720, scissor 0,0-1280,720 (+1 "
        "other scissors), bin select 0000000000000000 mask 0000000000000000, first vs "
        "00000000000000AB ps 0000000000000000\n"
        "bind\n"
        "    1 draws (3 vertices), window offset 0,-720, scissor 8,0-1280,720, bin select "
        "0000000000000000 mask 0000000000000000, first vs 00000000000000CD ps 0000000000000000\n"
        "    1 draws (3 vertices, 1 memexport), window offset 0,0, scissor 8,0-1280,720, bin "
        "select 0000000000000000 mask 0000000000000000, first vs 00000000000000CD ps "
        "0000000000000000\n"
        "  -> copied directly to 2 texture(s), memory copy skipped (other textures outdated)\n\n");
  CHECK_FALSE(dump.IsActive());
}

REX_TEST_CASE("FrameDump records a frame every 20 seconds", "[gpu][frame_dump]") {
  FrameDump dump;
  const FrameDump::Clock::time_point start{1h};
  dump.OnSwap(start, false);
  dump.OnSwap(start + 1h, false);
  dump.OnSwap(start + 2h, true);
  dump.OnSwap(start + 2h + 19s, true);
  CHECK_FALSE(dump.IsActive());
  dump.OnSwap(start + 2h + 20s, true);
  CHECK(dump.IsActive());
}

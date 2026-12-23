/**
 * @file        tests/unit/gpu/stencil_bits_test.cpp
 * @brief       Tests of the stencil bits noted for the tiles of a depth render target.
 *
 * @copyright   Copyright (c) 2026 Tom Clay <tomc@tctechstuff.com>
 *              All rights reserved.
 *
 * @license     BSD 3-Clause License
 *              See LICENSE file in the project root for full license text.
 */

#include "rex_test.h"

#include <rex/types.h>
#include <rex/xenos/register.h>

#include "gpu/xenos/pipeline/render_target/stencil_bits.h"

using rex::u32;
using rex::gpu::GetStencilBitsSetByDraw;
using rex::gpu::StencilBits;
using rex::xenos::StencilOp;
using rex::xenos::reg::RB_DEPTHCONTROL;
using rex::xenos::reg::RB_STENCILREFMASK;

REX_TEST_CASE("Stencil bits follow the tiles they are copied with", "[gpu]") {
  StencilBits source;
  StencilBits dest;
  source.Add(0x02);
  source.Replace(100, 200, 0x10);
  CHECK(source.Get(0, 100) == 0x02);
  CHECK(source.Get(100, 200) == 0x10);
  CHECK(source.Get(99, 101) == 0x12);

  dest.Replace(0, 2048, 0xFF);
  dest.Copy(source, 150, 250);
  CHECK(dest.Get(150, 200) == 0x10);
  CHECK(dest.Get(200, 250) == 0x02);
  CHECK(dest.Get(0, 150) == 0xFF);
  CHECK(dest.Get(250, 2048) == 0xFF);
}

REX_TEST_CASE("Stencil bits added after a copy or a replacement reach every tile", "[gpu]") {
  const StencilBits empty;
  StencilBits bits;
  bits.Add(0x03);
  bits.Copy(empty, 10, 20);
  CHECK(bits.Get(10, 20) == 0);
  bits.Add(0x03);
  CHECK(bits.Get(10, 20) == 0x03);
  bits.Replace(10, 20, 0x01);
  CHECK(bits.Get(10, 20) == 0x01);
  bits.Add(0x02);
  CHECK(bits.Get(10, 20) == 0x03);
}

REX_TEST_CASE("The stencil bits of a draw come from its operations", "[gpu]") {
  RB_DEPTHCONTROL control;
  control.value = 0;
  RB_STENCILREFMASK front;
  front.value = 0;
  front.stencilref = 0x12;
  front.stencilwritemask = 0x0F;
  RB_STENCILREFMASK back;
  back.value = 0;
  back.stencilref = 0x40;
  back.stencilwritemask = 0xF0;

  control.stencilzpass = StencilOp::kReplace;
  CHECK(GetStencilBitsSetByDraw(control, front, back) == 0);
  control.stencil_enable = 1;
  CHECK(GetStencilBitsSetByDraw(control, front, back) == 0x02);
  control.stencilzpass = StencilOp::kZero;
  CHECK(GetStencilBitsSetByDraw(control, front, back) == 0);
  control.stencilfail = StencilOp::kInvert;
  CHECK(GetStencilBitsSetByDraw(control, front, back) == 0x0F);
  control.stencilfail = StencilOp::kKeep;
  control.stencilzfail_bf = StencilOp::kReplace;
  CHECK(GetStencilBitsSetByDraw(control, front, back) == 0);
  control.backface_enable = 1;
  CHECK((GetStencilBitsSetByDraw(control, front, back) & 0x40) == 0x40);
}

/**
 * @file        tests/unit/gpu/index_buffer_binding_test.cpp
 * @brief       Unit tests for keeping guest memory bound as the index buffer
 *              (gpu/xenos/vulkan/index_buffer_binding.h)
 *
 * @license     BSD 3-Clause License
 *              See LICENSE file in the project root for full license text.
 */

#include "rex_test.h"

#include <rex/types.h>

#include "gpu/xenos/vulkan/index_buffer_binding.h"

using rex::u32;
using rex::u64;
using rex::gpu::vulkan::IndexBufferBindPlan;
using rex::gpu::vulkan::PlanIndexBufferBind;

namespace {

// Stands in for VkBuffer: 0 is the null handle.
using Buffer = u64;
using Binding = rex::gpu::vulkan::SharedIndexBufferBinding<Buffer>;

constexpr Buffer kGuestMemory = 0x10;
constexpr Buffer kConverted = 0x20;
constexpr u32 kGuestMemorySize = u32{1} << 29;

// A draw of 300 indices from guest memory.
IndexBufferBindPlan GuestDraw(Binding& binding, u32 index_size, u64 address, bool share = true) {
  return PlanIndexBufferBind(binding, share, kGuestMemory, index_size, address, 300,
                             kGuestMemorySize);
}

}  // namespace

REX_TEST_CASE("PlanIndexBufferBind binds guest memory once", "[gpu][vulkan][index_buffer]") {
  Binding binding;
  const IndexBufferBindPlan first = GuestDraw(binding, 2, 0x1000);
  CHECK(first.bind);
  CHECK(first.offset == 0);
  CHECK(first.first_index == 0x800);

  SECTION("a later draw with the same index size doesn't bind") {
    const IndexBufferBindPlan plan = GuestDraw(binding, 2, 0x8000);
    CHECK_FALSE(plan.bind);
    CHECK(plan.first_index == 0x4000);
  }

  SECTION("another index size binds again") {
    const IndexBufferBindPlan plan = GuestDraw(binding, 4, 0x1000);
    CHECK(plan.bind);
    CHECK(plan.offset == 0);
    CHECK(plan.first_index == 0x400);
  }

  SECTION("a new command buffer binds again") {
    binding = {};
    CHECK(GuestDraw(binding, 2, 0x1000).bind);
  }

  SECTION("indices up to the end of the buffer share the binding") {
    const IndexBufferBindPlan plan = GuestDraw(binding, 2, kGuestMemorySize - 600);
    CHECK_FALSE(plan.bind);
    CHECK(plan.first_index == (kGuestMemorySize - 600) / 2);
  }
}

REX_TEST_CASE("PlanIndexBufferBind binds at the own offset of a draw that can't share",
              "[gpu][vulkan][index_buffer]") {
  Binding binding;
  GuestDraw(binding, 2, 0x1000);
  IndexBufferBindPlan plan = {};
  u64 offset = 0;

  SECTION("with the setting off") {
    offset = 0x2000;
    plan = GuestDraw(binding, 2, offset, false);
  }

  SECTION("for a converted buffer") {
    offset = 0x40;
    plan = PlanIndexBufferBind(binding, false, kConverted, 2, offset, 300, kGuestMemorySize);
  }

  SECTION("for an address that isn't a multiple of the index size") {
    offset = 0x1002;
    plan = GuestDraw(binding, 4, offset);
  }

  SECTION("for indices past the end of the buffer") {
    offset = kGuestMemorySize - 598;
    plan = GuestDraw(binding, 2, offset);
  }

  SECTION("for an address past the end of the buffer") {
    offset = u64{kGuestMemorySize} + 0x1000;
    plan = GuestDraw(binding, 2, offset);
  }

  CHECK(plan.bind);
  CHECK(plan.offset == offset);
  CHECK(plan.first_index == 0);
  // The shared binding is gone.
  CHECK(GuestDraw(binding, 2, 0x1000).bind);
}

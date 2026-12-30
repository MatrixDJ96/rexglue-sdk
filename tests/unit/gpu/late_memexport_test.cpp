/**
 * @file        tests/unit/gpu/late_memexport_test.cpp
 * @brief       The output of a memexport that reaches guest memory after the draw.
 *
 * @license     BSD 3-Clause License
 *              See LICENSE file in the project root for full license text.
 */

#include "rex_test.h"

#include <array>

#include <rex/types.h>

#include "gpu/xenos/late_memexport.h"

TEST_CASE("MergeLateMemexport keeps what the guest wrote since the draw", "[gpu]") {
  const std::array<rex::u32, 4> before = {1, 2, 3, 4};
  const std::array<rex::u32, 4> output = {10, 20, 30, 40};
  std::array<rex::u32, 4> guest = {1, 2, 99, 4};
  rex::gpu::MergeLateMemexport(reinterpret_cast<rex::u8*>(guest.data()),
                               reinterpret_cast<const rex::u8*>(before.data()),
                               reinterpret_cast<const rex::u8*>(output.data()), 12);
  CHECK(guest == std::array<rex::u32, 4>{10, 20, 99, 4});
}

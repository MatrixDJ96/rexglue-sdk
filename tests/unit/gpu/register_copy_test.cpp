/**
 * @file        tests/unit/gpu/register_copy_test.cpp
 *
 * @license     BSD 3-Clause License
 *              See LICENSE file in the project root for full license text.
 */

#include "rex_test.h"

#include <array>
#include <optional>
#include <utility>

#include <rex/types.h>

#include "gpu/xenos/register_copy.h"

TEST_CASE("CopyChangedRegisters reports the span of registers that changed", "[gpu]") {
  using rex::u32;
  using Changed = std::optional<std::pair<u32, u32>>;
  std::array<u32, 6> registers = {1, 2, 3, 4, 5, 6};
  std::array<u32, 6> source;
  for (u32 i = 0; i < source.size(); ++i) {
    source[i] = rex::byte_swap(registers[i]);
  }
  CHECK(rex::gpu::CopyChangedRegisters(registers.data(), source.data(), 6) == std::nullopt);

  source[1] = rex::byte_swap(u32{20});
  source[4] = rex::byte_swap(u32{50});
  CHECK(rex::gpu::CopyChangedRegisters(registers.data(), source.data(), 6) == Changed({1, 4}));
  CHECK(registers == std::array<u32, 6>{1, 20, 3, 4, 50, 6});
  // Registers past the count stay.
  source[5] = 0;
  CHECK(rex::gpu::CopyChangedRegisters(registers.data(), source.data(), 5) == std::nullopt);
  CHECK(registers[5] == 6);
}

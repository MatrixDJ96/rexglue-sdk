/**
 * @file        tests/unit/gpu/register_copy_test.cpp
 *
 * @license     BSD 3-Clause License
 *              See LICENSE file in the project root for full license text.
 */

#include "rex_test.h"

#include <array>
#include <cstring>
#include <numeric>
#include <optional>
#include <utility>
#include <vector>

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

TEST_CASE("CopyChangedRegisters compares the bits of floats", "[gpu]") {
  using rex::u32;
  // Zero and a NaN with a payload.
  std::array<u32, 2> registers = {0x00000000, 0x7FC12345};
  std::array<u32, 2> source = {rex::byte_swap(registers[0]), rex::byte_swap(registers[1])};
  CHECK_FALSE(rex::gpu::CopyChangedRegisters(registers.data(), source.data(), 2).has_value());

  // Negative zero and a NaN with another payload.
  using Changed = std::optional<std::pair<u32, u32>>;
  source = {rex::byte_swap(u32{0x80000000}), rex::byte_swap(u32{0x7FC00001})};
  CHECK(rex::gpu::CopyChangedRegisters(registers.data(), source.data(), 2) == Changed({0, 1}));
  CHECK(registers == std::array<u32, 2>{0x80000000, 0x7FC00001});
}

TEST_CASE("CopyChangedRegisters reads an unaligned source", "[gpu]") {
  using rex::u32;
  const std::array<u32, 2> source = {rex::byte_swap(u32{0x11223344}),
                                     rex::byte_swap(u32{0x55667788})};
  alignas(u32) std::array<unsigned char, 12> ring = {};
  std::memcpy(ring.data() + 1, source.data(), sizeof(source));
  std::array<u32, 2> registers = {};
  CHECK(rex::gpu::CopyChangedRegisters(registers.data(),
                                       reinterpret_cast<const u32*>(ring.data() + 1), 2)
            .has_value());
  CHECK(registers == std::array<u32, 2>{0x11223344, 0x55667788});
}

TEST_CASE("CopyFloatConstantRuns packs the constants in the bitmap", "[gpu]") {
  using rex::u32;
  using rex::u64;
  std::vector<u32> constants(256 * 4);
  std::iota(constants.begin(), constants.end(), u32{0});
  // Runs at the start and the end of a word, a whole word, one constant, and none.
  const u64 bitmaps[][4] = {{0xC00000000000000F, ~u64{0}, 1, u64{1} << 63},
                            {0b1011011101111, 0, 0, 0xAAAAAAAAAAAAAAAA},
                            {}};
  for (const auto& bitmap : bitmaps) {
    std::vector<u32> expected;
    for (u32 i = 0; i < 256; ++i) {
      if (bitmap[i >> 6] & (u64{1} << (i & 63))) {
        expected.insert(expected.end(), constants.begin() + i * 4, constants.begin() + i * 4 + 4);
      }
    }
    // Nothing is written past the marked constants.
    expected.push_back(0xFFFFFFFF);
    std::vector<u32> packed(expected.size(), 0xFFFFFFFF);
    rex::gpu::CopyFloatConstantRuns(reinterpret_cast<rex::u8*>(packed.data()), constants.data(),
                                    bitmap);
    CHECK(packed == expected);
  }
}

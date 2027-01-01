/**
 * @file        gpu/xenos/register_copy.h
 *
 * @license     BSD 3-Clause License
 *              See LICENSE file in the project root for full license text.
 */

#pragma once

#include <bit>
#include <cstring>
#include <optional>
#include <utility>

#include <rex/types.h>

namespace rex::gpu {

/**
 * Copies big endian guest dwords to registers.
 *
 * @param source The guest dwords, with any alignment.
 * @return The offsets of the first and the last register that got another value, or nullopt when
 * none did.
 */
inline std::optional<std::pair<u32, u32>> CopyChangedRegisters(u32* registers, const u32* source,
                                                               u32 count) {
  std::optional<std::pair<u32, u32>> changed;
  for (u32 i = 0; i < count; ++i) {
    u32 value;
    std::memcpy(&value, source + i, sizeof(value));
    value = rex::byte_swap(value);
    if (registers[i] == value) {
      continue;
    }
    registers[i] = value;
    changed = {changed ? changed->first : i, i};
  }
  return changed;
}

/**
 * Packs the float constants marked in the usage bitmap of a shader, copying each run of consecutive
 * ones at once.
 *
 * @param destination Memory for 16 bytes per marked constant.
 * @param constants The first of the 256 float constants, 4 dwords each.
 */
inline void CopyFloatConstantRuns(u8* destination, const u32* constants,
                                  const u64 (&float_bitmap)[4]) {
  for (u32 i = 0; i < 4; ++i) {
    u64 bits = float_bitmap[i];
    while (bits) {
      const u32 first = static_cast<u32>(std::countr_zero(bits));
      const u32 run = static_cast<u32>(std::countr_one(bits >> first));
      const size_t bytes = sizeof(f32) * 4 * run;
      std::memcpy(destination, constants + (i << 8) + (first << 2), bytes);
      destination += bytes;
      // Adding the lowest bit clears its run and sets the bit after it, which was clear.
      bits &= bits + (u64{1} << first);
    }
  }
}

}  // namespace rex::gpu

/**
 * @file        gpu/xenos/register_copy.h
 *
 * @license     BSD 3-Clause License
 *              See LICENSE file in the project root for full license text.
 */

#pragma once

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

}  // namespace rex::gpu

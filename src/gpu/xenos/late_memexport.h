/**
 * @file        gpu/xenos/late_memexport.h
 * @brief       The output of a memexport that reaches guest memory after the draw
 *
 * @license     BSD 3-Clause License
 *              See LICENSE file in the project root for full license text.
 */

#pragma once

#include <cstring>

#include <rex/types.h>

namespace rex::gpu {

/**
 * Copies the output to guest memory, except the words the guest has changed since the draw.
 *
 * @param before What the guest memory held at the draw.
 * @param length The length in bytes, a multiple of 4.
 */
inline void MergeLateMemexport(u8* guest, const u8* before, const u8* output, u32 length) {
  for (u32 i = 0; i < length; i += sizeof(u32)) {
    if (!std::memcmp(guest + i, before + i, sizeof(u32))) {
      std::memcpy(guest + i, output + i, sizeof(u32));
    }
  }
}

}  // namespace rex::gpu

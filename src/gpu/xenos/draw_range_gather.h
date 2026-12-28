/**
 ******************************************************************************
 * Xenia : Xbox 360 Emulator Research Project                                 *
 ******************************************************************************
 * Copyright 2022 Ben Vanik. All rights reserved.                             *
 * Released under the BSD license - see LICENSE in the root for more details. *
 ******************************************************************************
 *
 * @modified    Tom Clay, 2026 - Adapted for ReXGlue runtime
 *
 * @modified    Rien Gupta, 2026 - Moved the vertex fetch range loop out of IssueDraw
 */

#pragma once

#include <utility>
#include <vector>

#include <rex/bit.h>
#include <rex/types.h>
#include <rex/xenos/fetch.h>

namespace rex::gpu {

enum class VertexFetchGatherError : u8 {
  kNone,
  /** The constant has the invalid vertex type and invalid constants are not allowed. */
  kInvalidType,
  /** The constant is not a vertex fetch constant. */
  kNotVertex,
};

struct VertexFetchGatherResult {
  VertexFetchGatherError error = VertexFetchGatherError::kNone;
  /** The index of the constant that failed. */
  u32 index = 0;
  /** The constant that failed. */
  xenos::VertexFetch fetch = {};
};

/**
 * Returns the bits of a word of 64 vertex fetch constants that are in a range of constants.
 *
 * @param word The index of the word, from first / 64 to last / 64.
 * @param first The index of the first constant of the range.
 * @param last The index of the last constant of the range, at least first.
 */
constexpr u64 VertexFetchRangeWordMask(u32 word, u32 first, u32 last) {
  u64 mask = ~u64{0};
  if (word == first >> 6) {
    mask &= ~u64{0} << (first & 63);
  }
  if (word == last >> 6) {
    mask &= ~u64{0} >> (63 - (last & 63));
  }
  return mask;
}

/**
 * Appends the byte ranges of the vertex fetch constants in the bitmap that are not in sync, without
 * requesting them. Stops at the first constant with a bad type.
 *
 * @param bitmap The vertex fetch constants the shader reads, 32 per word.
 * @param in_sync The constants whose ranges are already requested, 64 per word.
 * @param allow_invalid True to gather constants with the invalid vertex type.
 * @param get_fetch Returns the vertex fetch constant of an index.
 * @param ranges_out The ranges as start and length pairs in bytes, appended to.
 * @param gathered_out The constants whose ranges were appended, 64 per word.
 */
template <typename GetFetch>
VertexFetchGatherResult GatherVertexFetchRanges(const u32 (&bitmap)[3], const u64 (&in_sync)[2],
                                                bool allow_invalid, GetFetch&& get_fetch,
                                                std::vector<std::pair<u32, u32>>& ranges_out,
                                                u64 (&gathered_out)[2]) {
  gathered_out[0] = 0;
  gathered_out[1] = 0;
  for (u32 i = 0; i < 3; ++i) {
    u32 bits_remaining = bitmap[i] & ~static_cast<u32>(in_sync[i >> 1] >> ((i & 1) * 32));
    u32 j;
    while (rex::bit_scan_forward(bits_remaining, &j)) {
      bits_remaining &= ~(static_cast<u32>(1) << j);
      u32 index = i * 32 + j;
      xenos::VertexFetch fetch = get_fetch(index);
      switch (fetch.type) {
        case xenos::FetchConstantType::kVertex:
          break;
        case xenos::FetchConstantType::kInvalidVertex:
          if (allow_invalid) {
            break;
          }
          return {VertexFetchGatherError::kInvalidType, index, fetch};
        default:
          return {VertexFetchGatherError::kNotVertex, index, fetch};
      }
      u32 address = fetch.address;
      u32 size = fetch.size;
      ranges_out.emplace_back(address << 2, size << 2);
      gathered_out[index >> 6] |= static_cast<u64>(1) << (index & 63);
    }
  }
  return {};
}

}  // namespace rex::gpu

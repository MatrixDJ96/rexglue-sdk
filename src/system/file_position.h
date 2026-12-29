#pragma once

#include <cstdint>

namespace rex::system::file_detail {

// The kernel adapter passes UINT64_MAX when ByteOffset is absent. Zero
// explicitly addresses the first byte even on an already-open file.
constexpr uint64_t ResolveOffset(uint64_t requested, uint64_t position) {
  return requested == UINT64_MAX ? position : requested;
}

// Both reads and writes advance from the resolved offset, not the old cursor.
constexpr uint64_t EndPosition(uint64_t offset, uint64_t bytes_transferred) {
  return offset + bytes_transferred;
}

// The current-position sentinel is resolved by ReadInternal under the file
// lock on each page. Leave the other reserved offset untouched as before.
constexpr uint64_t SegmentOffset(uint64_t requested, uint32_t transferred) {
  return requested >= UINT64_MAX - 1 ? requested : requested + transferred;
}

}  // namespace rex::system::file_detail

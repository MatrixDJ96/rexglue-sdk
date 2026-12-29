// Scheduling decisions for the XMA hardware context. Units are 256-byte
// output blocks and packet-relative bit positions, not host audio frames.
#pragma once

#include <algorithm>
#include <cstdint>
#include <cstring>

namespace rex::audio::xma {

struct DrainPlan {
  uint32_t first;
  uint32_t count;
  uint32_t pending;
  uint32_t reserved;
};

// Never write through the guest's unread data. A partial write retains
// both the remaining samples and the limit for the next kick. Padding
// consumes budget on completion only, not a second iteration of Decode.
constexpr DrainPlan PlanDrain(uint32_t total, uint32_t pending, uint32_t limit, uint32_t requested,
                              uint32_t free, uint32_t padding) {
  if (pending == 0 || pending > total)
    return {0, 0, pending, 0};
  const uint32_t offset = total - pending;
  const uint32_t end = limit ? std::min(total, limit) : total;
  if (offset >= end)
    return {offset, 0, 0, std::min(free, padding)};
  const uint32_t count = std::min({end - offset, std::max(requested, 1u), free});
  const bool finished = offset + count == end;
  return {offset, count, finished ? 0u : pending - count,
          finished ? std::min(free - count, padding) : 0u};
}

// The read cursor belongs to the guest. The producer owns the write cursor.
// In particular, do not republish a stale read cursor from the start of Work.
template <typename Context>
inline void MergeDecoderFields(Context& fresh, const Context& before, const Context& data) {
  fresh.loop_count = data.loop_count;
  fresh.output_buffer_write_offset = data.output_buffer_write_offset;
  if (before.input_buffer_0_valid && !data.input_buffer_0_valid)
    fresh.input_buffer_0_valid = 0;
  if (before.input_buffer_1_valid && !data.input_buffer_1_valid)
    fresh.input_buffer_1_valid = 0;
  if (before.output_buffer_valid && !data.output_buffer_valid)
    fresh.output_buffer_valid = 0;
  fresh.input_buffer_read_offset = data.input_buffer_read_offset;
  fresh.error_status = data.error_status;
  fresh.current_buffer = data.current_buffer;
}

// Read exactly the two or three bytes containing a 15-bit frame length.
// A machine-word peek here could read past the final packet.
inline uint32_t FrameLength(const uint8_t* src, uint32_t offset) {
  const uint32_t left = offset % 8;
  const auto* p = src + offset / 8;
  const uint32_t word = (uint32_t(p[0]) << 16) | (uint32_t(p[1]) << 8) | (left > 1 ? p[2] : 0);
  return (word >> (9 - left)) & 0x7fff;
}

// Buffers point at packet payloads (no headers). The host decoder expects
// the original leading bit offset. Copy only the bytes intersecting the
// frame and clear the two partial bytes, even across a packet boundary.
inline bool CopyFrameBytes(uint8_t* dest, uint32_t capacity, const uint8_t* first,
                           const uint8_t* next, uint32_t payload, uint32_t offset, uint32_t bits) {
  const uint32_t start = offset / 8;
  const uint32_t left = offset % 8;
  if (!first || start >= payload || bits < 15 || bits >= 0x7fff)
    return false;
  const uint32_t count = (left + bits + 7) / 8;
  const uint32_t run = std::min(payload - start, count);
  if (count > capacity || count - run > payload || (count > run && !next))
    return false;
  std::memcpy(dest, first + start, run);
  if (count != run)
    std::memcpy(dest + run, next, count - run);
  dest[0] &= uint8_t(0xffu >> left);
  if (const auto end = (left + bits) % 8)
    dest[count - 1] &= uint8_t(0xffu << (8 - end));
  return true;
}

}  // namespace rex::audio::xma

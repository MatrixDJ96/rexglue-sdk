// Released under the BSD 3-Clause License. See LICENSE in the SDK root.
#include <algorithm>
#include <array>
#include <cstdint>

#include <catch2/catch_test_macros.hpp>
#include <rex/audio/xma/transfer.h>

namespace rex::audio {

TEST_CASE("XMA copies the exact bit range even when the header is split", "[audio]") {
  constexpr uint32_t n = 2044;
  std::array<uint8_t, n * 2> bytes{};
  for (uint32_t i = 0; i < bytes.size(); ++i)
    bytes[i] = (i * 73 + 19) ^ (i >> 3);
  const auto bit = [&](uint32_t k) { return (bytes[k / 8] >> (7 - k % 8)) & 1u; };
  for (unsigned left = 0; left < 8; ++left) {
    for (unsigned start : {0u, 57u, n - 4, n - 3, n - 2, n - 1}) {
      for (unsigned length : {15u, 16u, 17u, 31u, 32u, 33u, 511u, 2048u, 16351u, 16352u, 32688u}) {
        const auto offset = start * 8 + left;
        std::array<uint8_t, n * 2 + 1> actual{};
        actual.fill(0xa5);
        const bool ok = xma::CopyFrameBytes(actual.data(), n * 2, bytes.data(), bytes.data() + n, n,
                                            offset, length);
        REQUIRE(ok == (offset + length <= n * 16));
        if (!ok) {
          REQUIRE(actual.front() == 0xa5);
          continue;
        }
        auto expected = actual;
        const auto count = (left + length + 7) / 8;
        std::fill_n(expected.begin(), count, 0);
        for (unsigned k = 0; k < length; ++k) {
          expected[(k + left) / 8] |= bit(offset + k) << (7 - ((k + left) % 8));
        }
        REQUIRE(actual == expected);
        unsigned size = 0;
        for (unsigned k = 0; k < 15; ++k)
          size = size * 2 + bit(offset + k);
        CHECK(xma::FrameLength(actual.data(), left) == size);
      }
    }
  }
  std::array<uint8_t, 8> dst{};
  CHECK_FALSE(xma::CopyFrameBytes(dst.data(), 8, bytes.data(), nullptr, n, n * 8 - 4, 15));
  CHECK_FALSE(xma::CopyFrameBytes(dst.data(), 8, bytes.data(), nullptr, n, 0, 14));
  CHECK_FALSE(xma::CopyFrameBytes(dst.data(), 8, bytes.data(), nullptr, n, 0, 65));
  CHECK_FALSE(xma::CopyFrameBytes(dst.data(), 8, bytes.data(), nullptr, n, 0, 0x7fff));
}

TEST_CASE("XMA drains a loop without overwriting unread blocks or charging twice", "[audio]") {
  for (unsigned total : {4u, 8u}) {
    for (unsigned pending = 1; pending <= total; ++pending) {
      for (unsigned limit = 0; limit <= total; ++limit) {
        for (unsigned free = 0; free <= 10; ++free) {
          for (unsigned request : {0u, 1u, 2u, 4u, 8u, 15u}) {
            const auto part = xma::PlanDrain(total, pending, limit, request, free, 2);
            const auto begin = total - pending;
            const auto end = limit ? limit : total;
            const auto allowed = begin >= end ? 0 : end - begin;
            REQUIRE(part.first == begin);
            REQUIRE(part.count + part.reserved <= free);
            REQUIRE(part.count == std::min({allowed, free, std::max(1u, request)}));
            REQUIRE(part.pending == (part.count == allowed ? 0u : pending - part.count));
            if (part.pending)
              REQUIRE(part.reserved == 0);
            const auto rest = xma::PlanDrain(total, part.pending, limit, 15, 12, 2);
            REQUIRE(part.count + rest.count == allowed);
            REQUIRE(part.reserved + rest.reserved <= 2);
            REQUIRE(rest.pending == 0);
          }
        }
      }
    }
  }
}

TEST_CASE("A decoder update keeps newer guest cursors and refills", "[audio]") {
  struct Context {
    uint32_t loop_count = 3, output_buffer_write_offset = 7, output_buffer_read_offset = 2;
    uint32_t input_buffer_0_valid = 1, input_buffer_1_valid = 0, output_buffer_valid = 1;
    uint32_t input_buffer_read_offset = 32, error_status = 0, current_buffer = 0;
  };
  Context before, guest, decoder;
  guest.output_buffer_read_offset = 6;
  guest.input_buffer_1_valid = 1;
  decoder.input_buffer_0_valid = 0;
  decoder.current_buffer = 1;
  decoder.output_buffer_write_offset = 11;
  decoder.loop_count = 2;
  xma::MergeDecoderFields(guest, before, decoder);
  CHECK(guest.output_buffer_read_offset == 6);
  CHECK(guest.output_buffer_write_offset == 11);
  CHECK(guest.input_buffer_0_valid == 0);
  CHECK(guest.input_buffer_1_valid == 1);
  CHECK(guest.current_buffer == 1);
  CHECK(guest.loop_count == 2);
}

}  // namespace rex::audio

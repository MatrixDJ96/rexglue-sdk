/**
 * @file        tests/unit/base/stream_test.cpp
 *
 * @copyright   Copyright (c) 2026 Tom Clay <tomc@tctechstuff.com>
 *              All rights reserved.
 *
 * @license     BSD 3-Clause License
 *              See LICENSE file in the project root for full license text.
 */

#include <array>
#include <cstdint>
#include <cstring>

#include "rex_test.h"

#include <rex/memory/stream.h>

using rex::memory::BitStream;
using rex::memory::ByteStream;

REX_TEST_CASE("ByteStream tracks its data, size and offset", "[base][stream][bytestream]") {
  {
    std::array<u8, 16> buffer{};
    rex::memory::ByteStream stream(buffer.data(), buffer.size());

    CHECK(stream.GetData() == buffer.data());
    CHECK(stream.GetSize() == 16);
    CHECK(stream.GetOffset() == 0);
  }
  {
    std::array<u8, 16> buffer{};
    rex::memory::ByteStream stream(buffer.data(), buffer.size(), 8);

    CHECK(stream.GetOffset() == 8);
  }
  {
    std::array<u8, 16> buffer{};
    rex::memory::ByteStream stream(buffer.data(), buffer.size());

    stream.Advance(4);
    CHECK(stream.GetOffset() == 4);

    stream.Advance(8);
    CHECK(stream.GetOffset() == 12);
  }
  {
    std::array<u8, 16> buffer{};
    rex::memory::ByteStream stream(buffer.data(), buffer.size());

    stream.SetOffset(10);
    CHECK(stream.GetOffset() == 10);

    stream.SetOffset(0);
    CHECK(stream.GetOffset() == 0);
  }
}

REX_TEST_CASE("ByteStream Write and Read span", "[base][stream][bytestream]") {
  std::array<u8, 16> buffer{};
  rex::memory::ByteStream stream(buffer.data(), buffer.size());

  std::array<u8, 4> write_data = {0x11, 0x22, 0x33, 0x44};
  stream.Write(write_data.data(), write_data.size());

  CHECK(stream.GetOffset() == 4);
  CHECK(buffer[0] == 0x11);
  CHECK(buffer[1] == 0x22);
  CHECK(buffer[2] == 0x33);
  CHECK(buffer[3] == 0x44);

  stream.SetOffset(0);
  std::array<u8, 4> read_data{};
  stream.Read(read_data.data(), read_data.size());

  CHECK(read_data == write_data);
  CHECK(stream.GetOffset() == 4);
}

REX_TEST_CASE("ByteStream Write and Read template primitives", "[base][stream][bytestream]") {
  std::array<u8, 32> buffer{};
  rex::memory::ByteStream stream(buffer.data(), buffer.size());

  stream.Write<u8>(0x12);
  stream.Write<u16>(0x3456);
  stream.Write<u32>(0x789ABCDE);
  stream.Write<u64>(0xFEDCBA9876543210);

  CHECK(stream.GetOffset() == 1 + 2 + 4 + 8);

  stream.SetOffset(0);
  CHECK(stream.Read<u8>() == 0x12);
  CHECK(stream.Read<u16>() == 0x3456);
  CHECK(stream.Read<u32>() == 0x789ABCDE);
  CHECK(stream.Read<u64>() == 0xFEDCBA9876543210);
}

REX_TEST_CASE("ByteStream Write and Read void* overloads", "[base][stream][bytestream]") {
  std::array<u8, 16> buffer{};
  rex::memory::ByteStream stream(buffer.data(), buffer.size());

  const char* msg = "test";
  stream.Write(msg, 4);

  stream.SetOffset(0);
  char read_buf[5] = {};
  stream.Read(read_buf, 4);

  CHECK(std::memcmp(read_buf, msg, 4) == 0);
}

REX_TEST_CASE("ByteStream Write and Read std::string", "[base][stream][bytestream]") {
  std::array<u8, 64> buffer{};
  rex::memory::ByteStream stream(buffer.data(), buffer.size());

  std::string original = "Hello, World!";
  stream.Write(std::string_view(original));

  stream.SetOffset(0);
  std::string result = stream.Read<std::string>();

  CHECK(result == original);
}

REX_TEST_CASE("ByteStream Write and Read std::u16string", "[base][stream][bytestream]") {
  std::array<u8, 64> buffer{};
  rex::memory::ByteStream stream(buffer.data(), buffer.size());

  std::u16string original = u"Unicode\u00AE";
  stream.Write(std::u16string_view(original));

  stream.SetOffset(0);
  std::u16string result = stream.Read<std::u16string>();

  CHECK(result == original);
}

REX_TEST_CASE("ByteStream empty string round trip", "[base][stream][bytestream]") {
  std::array<u8, 16> buffer{};
  rex::memory::ByteStream stream(buffer.data(), buffer.size());

  stream.Write(std::string_view(""));

  stream.SetOffset(0);
  std::string result = stream.Read<std::string>();

  CHECK(result.empty());
}

REX_TEST_CASE("BitStream tracks its buffer, size and offset", "[base][stream][bitstream]") {
  {
    std::array<u8, 16> buffer{};
    rex::memory::BitStream stream(buffer.data(), buffer.size() * 8);

    CHECK(stream.GetBuffer() == buffer.data());
    CHECK(stream.GetSizeBits() == 128);
    CHECK(stream.GetOffsetBits() == 0);
    CHECK(stream.GetBitsRemaining() == 128);
  }
  {
    std::array<u8, 16> buffer{};
    rex::memory::BitStream stream(buffer.data(), buffer.size() * 8);

    stream.SetOffset(32);
    CHECK(stream.GetOffsetBits() == 32);
    CHECK(stream.GetBitsRemaining() == 96);
  }
  {
    std::array<u8, 16> buffer{};
    rex::memory::BitStream stream(buffer.data(), buffer.size() * 8);

    stream.Advance(10);
    CHECK(stream.GetOffsetBits() == 10);

    stream.Advance(5);
    CHECK(stream.GetOffsetBits() == 15);
  }
}

REX_TEST_CASE("BitStream Peek reads without advancing", "[base][stream][bitstream]") {
  std::array<u8, 16> buffer = {0xAB, 0xCD, 0xEF, 0x12, 0x34, 0x56, 0x78, 0x9A};
  rex::memory::BitStream stream(buffer.data(), buffer.size() * 8);

  u64 val1 = stream.Peek(8);
  CHECK(stream.GetOffsetBits() == 0);

  u64 val2 = stream.Peek(8);
  CHECK(val1 == val2);
}

REX_TEST_CASE("BitStream Read advances offset", "[base][stream][bitstream]") {
  std::array<u8, 16> buffer = {0xAB, 0xCD, 0xEF, 0x12, 0x34, 0x56, 0x78, 0x9A};
  rex::memory::BitStream stream(buffer.data(), buffer.size() * 8);

  stream.Read(8);
  CHECK(stream.GetOffsetBits() == 8);

  stream.Read(16);
  CHECK(stream.GetOffsetBits() == 24);
}

REX_TEST_CASE("BitStream Read byte aligned values", "[base][stream][bitstream]") {
  std::array<u8, 16> buffer = {0xAB, 0xCD, 0xEF, 0x12, 0x34, 0x56, 0x78, 0x9A};
  rex::memory::BitStream stream(buffer.data(), buffer.size() * 8);

  CHECK(stream.Read(8) == 0xAB);
  CHECK(stream.Read(8) == 0xCD);
  CHECK(stream.Read(8) == 0xEF);
}

REX_TEST_CASE("BitStream Read 16-bit aligned", "[base][stream][bitstream]") {
  std::array<u8, 16> buffer = {0xAB, 0xCD, 0xEF, 0x12, 0x34, 0x56, 0x78, 0x9A};
  rex::memory::BitStream stream(buffer.data(), buffer.size() * 8);

  CHECK(stream.Read(16) == 0xABCD);
  CHECK(stream.Read(16) == 0xEF12);
}

REX_TEST_CASE("BitStream Read 32-bit aligned", "[base][stream][bitstream]") {
  std::array<u8, 16> buffer = {0xAB, 0xCD, 0xEF, 0x12, 0x34, 0x56, 0x78, 0x9A};
  rex::memory::BitStream stream(buffer.data(), buffer.size() * 8);

  CHECK(stream.Read(32) == 0xABCDEF12);
}

REX_TEST_CASE("BitStream Read unaligned", "[base][stream][bitstream]") {
  std::array<u8, 16> buffer = {0xAB, 0xCD, 0xEF, 0x12, 0x34, 0x56, 0x78, 0x9A};
  rex::memory::BitStream stream(buffer.data(), buffer.size() * 8);

  CHECK(stream.Read(4) == 0xA);

  CHECK(stream.Read(4) == 0xB);

  CHECK(stream.Read(8) == 0xCD);
}

REX_TEST_CASE("BitStream Read single bits", "[base][stream][bitstream]") {
  std::array<u8, 16> buffer = {0xAB, 0xCD, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00};
  rex::memory::BitStream stream(buffer.data(), buffer.size() * 8);

  CHECK(stream.Read(1) == 1);
  CHECK(stream.Read(1) == 0);
  CHECK(stream.Read(1) == 1);
  CHECK(stream.Read(1) == 0);
  CHECK(stream.Read(1) == 1);
  CHECK(stream.Read(1) == 0);
  CHECK(stream.Read(1) == 1);
  CHECK(stream.Read(1) == 1);
}

REX_TEST_CASE("BitStream Read crossing byte boundary", "[base][stream][bitstream]") {
  std::array<u8, 16> buffer = {0xFF, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00};
  rex::memory::BitStream stream(buffer.data(), buffer.size() * 8);

  stream.Advance(4);

  CHECK(stream.Read(8) == 0xF0);
}

REX_TEST_CASE("BitStream Write byte aligned", "[base][stream][bitstream]") {
  std::array<u8, 16> buffer{};
  rex::memory::BitStream stream(buffer.data(), buffer.size() * 8);

  stream.Write(0xAB, 8);
  CHECK(stream.GetOffsetBits() == 8);

  stream.SetOffset(0);
  CHECK(stream.Read(8) == 0xAB);
}

REX_TEST_CASE("BitStream Write 16-bit value", "[base][stream][bitstream]") {
  std::array<u8, 16> buffer{};
  rex::memory::BitStream stream(buffer.data(), buffer.size() * 8);

  stream.Write(0x1234, 16);

  stream.SetOffset(0);
  CHECK(stream.Read(16) == 0x1234);
}

REX_TEST_CASE("BitStream Write unaligned", "[base][stream][bitstream]") {
  std::array<u8, 16> buffer{};
  rex::memory::BitStream stream(buffer.data(), buffer.size() * 8);

  stream.Write(0xA, 4);
  stream.Write(0xB, 4);

  stream.SetOffset(0);
  CHECK(stream.Read(8) == 0xAB);
}

REX_TEST_CASE("BitStream Write preserves surrounding bits", "[base][stream][bitstream]") {
  std::array<u8, 16> buffer = {0xFF, 0xFF, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00};
  rex::memory::BitStream stream(buffer.data(), buffer.size() * 8);

  stream.Advance(4);
  stream.Write(0x0, 4);

  stream.SetOffset(0);
  CHECK(stream.Read(4) == 0xF);
  CHECK(stream.Read(4) == 0x0);
}

REX_TEST_CASE("BitStream Read zero bits returns zero", "[base][stream][bitstream]") {
  std::array<u8, 16> buffer = {0xFF, 0xFF, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00};
  rex::memory::BitStream stream(buffer.data(), buffer.size() * 8);

  CHECK(stream.Read(0) == 0);
  CHECK(stream.GetOffsetBits() == 0);
}

REX_TEST_CASE("BitStream maximum bits (57)", "[base][stream][bitstream]") {
  std::array<u8, 16> buffer = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
  rex::memory::BitStream stream(buffer.data(), buffer.size() * 8);

  u64 expected = (1ULL << 57) - 1;
  CHECK(stream.Read(57) == expected);
}

REX_TEST_CASE("BitStream reads up to the last bit of its buffer", "[base][stream][bitstream]") {
  std::array<u8, 3> buffer = {0x12, 0x34, 0x57};
  rex::memory::BitStream stream(buffer.data(), buffer.size() * 8);

  stream.SetOffset(9);
  CHECK(stream.Read(15) == 0x3457);
  stream.SetOffset(23);
  CHECK(stream.Read(1) == 1);
}

REX_TEST_CASE("BitStream Copy takes only the bits asked for", "[base][stream][bitstream]") {
  // The payloads of two XMA packets.
  constexpr u32 kPayload = 2044;
  std::array<u8, size_t{kPayload} * 2> bytes{};
  for (u32 i = 0; i < bytes.size(); ++i) {
    bytes[i] = static_cast<u8>((i * 73 + 19) ^ (i >> 3));
  }
  const auto bit = [&](u32 k) { return (bytes[k / 8] >> (7 - k % 8)) & 1u; };
  for (u32 left = 0; left < 8; ++left) {
    for (u32 start : {0u, 57u, kPayload - 4, kPayload - 3, kPayload - 2, kPayload - 1}) {
      for (u32 length : {15u, 16u, 17u, 31u, 32u, 33u, 511u, 2048u, 16351u, 16352u, 32688u}) {
        const u32 offset = start * 8 + left;
        if (offset + length > bytes.size() * 8) {
          continue;
        }
        CAPTURE(offset, length);
        std::array<u8, size_t{kPayload} * 2 + 1> actual{};
        std::array<u8, size_t{kPayload} * 2 + 1> expected{};
        for (u32 k = 0; k < length; ++k) {
          expected[(k + left) / 8] |= static_cast<u8>(bit(offset + k) << (7 - (k + left) % 8));
        }
        BitStream stream(bytes.data(), bytes.size() * 8);
        stream.SetOffset(offset);
        REQUIRE(stream.Copy(actual.data(), length) == left);
        REQUIRE(actual == expected);
      }
    }
  }
}

REX_TEST_CASE("BitStream GetBitsRemaining decreases", "[base][stream][bitstream]") {
  std::array<u8, 16> buffer{};
  rex::memory::BitStream stream(buffer.data(), 64);

  CHECK(stream.GetBitsRemaining() == 64);

  stream.Read(16);
  CHECK(stream.GetBitsRemaining() == 48);

  stream.Read(32);
  CHECK(stream.GetBitsRemaining() == 16);
}

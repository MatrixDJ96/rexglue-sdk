#include <catch2/catch_test_macros.hpp>

#include <array>

#include "system/file_position.h"

using namespace rex::system;

TEST_CASE("Positioned transfers advance from the requested offset", "[system][file]") {
  using namespace file_detail;
  uint64_t cursor = 65536;
  cursor = EndPosition(ResolveOffset(0, cursor), 31);
  CHECK(cursor == 31);
  cursor = EndPosition(ResolveOffset(512, cursor), 32);
  CHECK(cursor == 544);
  cursor = EndPosition(ResolveOffset(UINT64_MAX, cursor), 7);
  CHECK(cursor == 551);
}

TEST_CASE("Scatter offsets distinguish explicit rewind from sequential IO", "[system][scatter]") {
  using namespace file_detail;
  for (uint64_t start : std::array<uint64_t, 4>{0, 83, 1ull << 34, UINT64_MAX}) {
    uint64_t cursor = 49152;
    const auto base = start == UINT64_MAX ? cursor : start;
    uint32_t transferred = 0;
    for (auto bytes : {4096u, 4096u, 201u}) {
      auto offset = ResolveOffset(SegmentOffset(start, transferred), cursor);
      CHECK(offset == base + transferred);
      cursor = EndPosition(offset, bytes);
      transferred += bytes;
    }
    CHECK(ResolveOffset(UINT64_MAX, cursor) == base + 8393);
    CHECK(ResolveOffset(0, cursor) == 0);
  }
  CHECK(SegmentOffset(UINT64_MAX - 1, 4096) == UINT64_MAX - 1);
}

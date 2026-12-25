/**
 * @file        tests/unit/gpu/vulkan_occlusion_query_ring_test.cpp
 * @brief       Reuse of the host occlusion queries and scaling of their results.
 *
 * @copyright   Copyright (c) 2026 Tom Clay <tomc@tctechstuff.com>
 *              All rights reserved.
 *
 * @license     BSD 3-Clause License
 *              See LICENSE file in the project root for full license text.
 */

#include "rex_test.h"

#include <optional>
#include <set>

#include <rex/types.h>

#include "gpu/xenos/occlusion_query_ring.h"

using rex::u32;
using rex::u64;
using rex::gpu::IsOcclusionQueryEnd;
using rex::gpu::OcclusionQueryRing;
using rex::gpu::OcclusionSamplesToGuest;
using rex::gpu::PendingOcclusionResults;

REX_TEST_CASE("An occlusion query block serves one submission", "[gpu]") {
  OcclusionQueryRing ring;
  CHECK_FALSE(ring.Take(1));
  const auto first = ring.StartBlock(1, 0);
  REQUIRE(first);
  CHECK(ring.Take(1) == first);
  CHECK(ring.Take(1) == *first + 1);
  CHECK_FALSE(ring.Take(2));
  REQUIRE(ring.StartBlock(2, 0));
  CHECK_FALSE(ring.Take(1));
  CHECK(ring.Take(2));
}

REX_TEST_CASE("Occlusion queries are distinct and in the pool until the GPU completes them",
              "[gpu]") {
  OcclusionQueryRing ring;
  std::set<u32> taken;
  for (u32 block = 0; block < OcclusionQueryRing::kBlockCount; ++block) {
    REQUIRE(ring.StartBlock(1 + block / 2, 0));
    for (u32 i = 0; i < OcclusionQueryRing::kBlockSize; ++i) {
      const auto query = ring.Take(1 + block / 2);
      REQUIRE(query);
      CHECK(*query < OcclusionQueryRing::kQueryCount);
      CHECK(taken.insert(*query).second);
    }
    CHECK_FALSE(ring.Take(1 + block / 2));
  }
  // Every block waits for the GPU, the oldest for submission 1.
  CHECK_FALSE(ring.StartBlock(100, 0));
  CHECK(ring.StartBlock(100, 1));
  CHECK(ring.StartBlock(100, 1));
  CHECK_FALSE(ring.StartBlock(100, 1));
}

REX_TEST_CASE("Scaled occlusion samples round to guest samples and never hide a visible object",
              "[gpu]") {
  CHECK(OcclusionSamplesToGuest(0, 9) == 0);
  CHECK(OcclusionSamplesToGuest(1, 9) == 1);
  CHECK(OcclusionSamplesToGuest(900, 9) == 100);
  CHECK(OcclusionSamplesToGuest(905, 9) == 101);
  CHECK(OcclusionSamplesToGuest(7, 1) == 7);
}

REX_TEST_CASE("The end of every tile of an occlusion query is an end", "[gpu]") {
  // Fable II with two tiles: an end and a begin record per tile, only the last end is marked.
  constexpr u32 kTileEnds[] = {0x1000, 0x1040};
  std::optional<u32> open;
  for (u32 tile = 0; tile < 2; ++tile) {
    const u32 begin = kTileEnds[tile] + 32;
    CHECK_FALSE(IsOcclusionQueryEnd(begin, false, open));
    open = begin;
    CHECK(IsOcclusionQueryEnd(kTileEnds[tile], tile == 1, open));
    open.reset();
  }
  // Another query that begins while one is open, and an end whose begin was not seen.
  CHECK_FALSE(IsOcclusionQueryEnd(0x2020, false, 0x1020));
  CHECK_FALSE(IsOcclusionQueryEnd(0x1000, false, std::nullopt));
  CHECK(IsOcclusionQueryEnd(0x1000, true, std::nullopt));
}

REX_TEST_CASE("Occlusion results are written in the order the queries ended", "[gpu]") {
  PendingOcclusionResults results;
  CHECK_FALSE(results.TakeCompleted(100));
  // Tile 0 is measured and tile 1 is not, which must not be written first.
  results.Add(0x1000, 7, 5);
  results.Add(0x1040, std::nullopt, 6);
  CHECK(results.GetLastSubmission() == 5);
  CHECK_FALSE(results.TakeCompleted(4));
  const auto tile_0 = results.TakeCompleted(5);
  REQUIRE(tile_0);
  CHECK(tile_0->address == 0x1000);
  CHECK(tile_0->host_query == 7u);
  const auto tile_1 = results.TakeCompleted(5);
  REQUIRE(tile_1);
  CHECK(tile_1->address == 0x1040);
  CHECK_FALSE(tile_1->host_query);
  CHECK(results.IsEmpty());
  // With nothing to wait for, a query that was not measured is written at once.
  results.Add(0x1040, std::nullopt, 9);
  const auto unmeasured = results.TakeCompleted(0);
  REQUIRE(unmeasured);
  CHECK_FALSE(unmeasured->nothing_drawn);
  // A tile without draws, which must not count as visible, waits for the tile before it.
  results.Add(0x1000, 8, 10);
  results.Add(0x1040, std::nullopt, 11, true);
  CHECK_FALSE(results.TakeCompleted(9));
  REQUIRE(results.TakeCompleted(10));
  const auto empty_tile = results.TakeCompleted(10);
  REQUIRE(empty_tile);
  CHECK(empty_tile->nothing_drawn);
}

REX_TEST_CASE("A record used again gets only the result of its newest occlusion query", "[gpu]") {
  PendingOcclusionResults results;
  results.Add(0x1000, 1, 5);
  results.Add(0x1040, 2, 5);
  results.Add(0x1000, 3, 6);
  REQUIRE(results.TakeCompleted(5));
  CHECK_FALSE(results.TakeCompleted(5));
  const auto newest = results.TakeCompleted(6);
  REQUIRE(newest);
  CHECK(newest->address == 0x1000);
  CHECK(newest->host_query == 3u);
}

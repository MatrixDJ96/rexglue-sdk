/**
 * @file        tests/unit/gpu/vulkan_occlusion_query_ring_test.cpp
 * @brief       Reuse of the host occlusion queries, and the sums and scaling of their results.
 *
 * @license     BSD 3-Clause License
 *              See LICENSE file in the project root for full license text.
 */

#include "rex_test.h"

#include <optional>
#include <set>
#include <utility>
#include <vector>

#include <rex/types.h>

#include "gpu/xenos/occlusion_query_ring.h"

using rex::u32;
using rex::u64;
using rex::gpu::IsOcclusionQueryEnd;
using rex::gpu::OcclusionQueryRing;
using rex::gpu::OcclusionSamplesToGuest;
using rex::gpu::PendingOcclusionResults;

namespace {

/** Answers every host query with a count and logs the reads and the results. */
struct FakeQueryReader {
  using Calls = std::vector<std::pair<u32, u32>>;
  using Output = std::vector<std::pair<u32, std::optional<u64>>>;

  PendingOcclusionResults results;
  Calls calls;
  Output output;
  std::optional<u32> failed_query;

  static u64 GetSamples(u32 query) { return u64{query} << 34; }

  void Deliver(u64 completed_submission) {
    results.DeliverCompleted(
        completed_submission,
        [this](u32 first, u32 count, u64* samples) {
          calls.emplace_back(first, count);
          if (failed_query && *failed_query >= first && *failed_query - first < count) {
            samples[0] = 123;
            return false;
          }
          for (u32 i = 0; i < count; ++i) {
            samples[i] = GetSamples(first + i);
          }
          return true;
        },
        [this](u32 address, std::optional<u64> samples) { output.emplace_back(address, samples); });
  }
};

}  // namespace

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
  CHECK(OcclusionSamplesToGuest(904, 9) == 100);
  CHECK(OcclusionSamplesToGuest(905, 9) == 101);
  CHECK(OcclusionSamplesToGuest(6, 4) == 2);
  CHECK(OcclusionSamplesToGuest(UINT64_MAX, 4) == u64{1} << 62);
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
  FakeQueryReader reader;
  reader.Deliver(100);
  CHECK(reader.output.empty());
  // Tile 0 is measured and tile 1 is not, which must not be written first.
  reader.results.Add(0x1000, 7, 5);
  reader.results.Add(0x1040, std::nullopt, 6);
  CHECK(reader.results.GetLastSubmission() == 5);
  reader.Deliver(4);
  CHECK(reader.output.empty());
  reader.Deliver(5);
  CHECK(reader.output ==
        FakeQueryReader::Output{{0x1000, FakeQueryReader::GetSamples(7)}, {0x1040, std::nullopt}});
  CHECK(reader.results.IsEmpty());
  // With nothing to wait for, a query that was not measured is written at once.
  reader.output.clear();
  reader.results.Add(0x1040, std::nullopt, 9);
  reader.Deliver(0);
  CHECK(reader.output == FakeQueryReader::Output{{0x1040, std::nullopt}});
  // A tile without draws, which must not count as visible, waits for the tile before it.
  reader.output.clear();
  reader.results.Add(0x1000, 8, 10);
  reader.results.Add(0x1040, std::nullopt, 11, true);
  reader.Deliver(9);
  CHECK(reader.output.empty());
  reader.Deliver(10);
  CHECK(reader.output ==
        FakeQueryReader::Output{{0x1000, FakeQueryReader::GetSamples(8)}, {0x1040, 0}});
}

REX_TEST_CASE("A record used again gets only the result of its newest occlusion query", "[gpu]") {
  FakeQueryReader reader;
  // The part of the replaced query must not count for the next one.
  reader.results.AddPart(4, 5);
  reader.results.Add(0x1000, 5, 5);
  reader.results.Add(0x1040, 6, 5);
  reader.results.Add(0x1000, 3, 6);
  reader.Deliver(5);
  CHECK(reader.output == FakeQueryReader::Output{{0x1040, FakeQueryReader::GetSamples(6)}});
  reader.Deliver(6);
  REQUIRE(reader.output.size() == 2);
  CHECK(reader.output.back() ==
        FakeQueryReader::Output::value_type(0x1000, FakeQueryReader::GetSamples(3)));
}

REX_TEST_CASE("Occlusion query reads stop at gaps, repeats and incomplete submissions", "[gpu]") {
  FakeQueryReader reader;
  reader.results.Add(10, 0, 5);
  reader.results.Add(11, 1, 5);
  reader.results.Add(12, 4, 5);
  reader.results.Add(13, 4, 5);
  reader.results.Add(14, 5, 6);
  reader.results.Add(15, 6, 9);
  reader.Deliver(4);
  CHECK(reader.calls.empty());
  reader.Deliver(6);
  CHECK(reader.calls == FakeQueryReader::Calls{{0, 2}, {4, 1}, {4, 1}, {5, 1}});
  REQUIRE(reader.output.size() == 5);
  CHECK(reader.output.front().second == u64{0});
  CHECK(reader.output.back().second == FakeQueryReader::GetSamples(5));
  reader.Deliver(9);
  CHECK(reader.results.IsEmpty());
  CHECK(reader.output.back().first == 15);
}

REX_TEST_CASE("A failed read of occlusion queries does not lose the others", "[gpu]") {
  FakeQueryReader reader;
  reader.failed_query = 8;
  reader.results.Add(3, 7, 1);
  reader.results.Add(1, 8, 1);
  reader.results.Add(2, 9, 1);
  reader.Deliver(1);
  CHECK(reader.calls == FakeQueryReader::Calls{{7, 3}, {7, 1}, {8, 1}, {9, 1}});
  CHECK(reader.output == FakeQueryReader::Output{{3, FakeQueryReader::GetSamples(7)},
                                                 {1, std::nullopt},
                                                 {2, FakeQueryReader::GetSamples(9)}});
  // A single query is not read twice.
  reader.results.Add(1, 8, 1);
  reader.Deliver(1);
  CHECK(reader.calls.size() == 5);
  CHECK_FALSE(reader.output.back().second);
}

REX_TEST_CASE("Occlusion queries are read in bounded batches", "[gpu]") {
  FakeQueryReader reader;
  for (u32 i = 0; i < 131; ++i) {
    reader.results.Add(i, 1024 + i, 8);
  }
  reader.results.Add(131, 0, 8);
  reader.Deliver(8);
  CHECK(reader.calls == FakeQueryReader::Calls{{1024, 64}, {1088, 64}, {1152, 3}, {0, 1}});
  REQUIRE(reader.output.size() == 132);
  for (u32 i = 0; i < 132; ++i) {
    CHECK(reader.output[i].first == i);
  }
}

REX_TEST_CASE("A guest occlusion query gets the sum of its parts once", "[gpu]") {
  // The guest ends the query before or after the GPU completes each part.
  for (u32 completed_before_end = 0; completed_before_end <= 2; ++completed_before_end) {
    FakeQueryReader reader;
    reader.results.AddPart(1, 1);
    reader.results.AddPart(2, 2);
    reader.Deliver(completed_before_end);
    CHECK(reader.output.empty());
    // The title doesn't wait for a query that it has not ended.
    CHECK(reader.results.GetLastSubmission() == 0);
    reader.results.Add(0x1040, 3, 3);
    reader.Deliver(2);
    CHECK(reader.output.empty());
    reader.Deliver(3);
    reader.Deliver(4);
    CHECK(reader.output == FakeQueryReader::Output{{0x1040, FakeQueryReader::GetSamples(6)}});
  }
}

REX_TEST_CASE("Hidden, failed and abandoned parts of occlusion queries stay distinct", "[gpu]") {
  FakeQueryReader reader;
  reader.failed_query = 9;
  // Query 0 has no samples.
  reader.results.AddPart(0, 1);
  reader.results.Add(0x1000, 0, 1);
  // One part could not be read.
  reader.results.AddPart(9, 1);
  reader.results.Add(0x1040, 2, 1);
  // The guest never ended the query of the first part.
  reader.results.AddPart(4, 1);
  reader.results.Abandon();
  reader.results.Add(0x1080, 6, 1);
  reader.Deliver(1);
  CHECK(reader.output == FakeQueryReader::Output{{0x1000, 0},
                                                 {0x1040, std::nullopt},
                                                 {0x1080, FakeQueryReader::GetSamples(6)}});
}

REX_TEST_CASE("The sum of the parts of an occlusion query saturates", "[gpu]") {
  PendingOcclusionResults results;
  results.AddPart(0, 1);
  results.Add(0x1000, 1, 1);
  std::optional<u64> sum;
  results.DeliverCompleted(
      1,
      [](u32 first, u32 count, u64* samples) {
        for (u32 i = 0; i < count; ++i) {
          samples[i] = first + i ? 42 : UINT64_MAX - 5;
        }
        return true;
      },
      [&](u32, std::optional<u64> samples) { sum = samples; });
  CHECK(sum == UINT64_MAX);
}

REX_TEST_CASE("Only a skipped draw makes an occlusion query count as visible", "[gpu]") {
  FakeQueryReader reader;
  // No draw at all, then no draw since the last part.
  reader.results.Add(0x1000, std::nullopt, 1, true);
  reader.results.AddPart(17, 1);
  reader.results.Add(0x1040, std::nullopt, 1, true);
  // A skipped draw, alone and after parts that were measured.
  reader.results.Add(0x1080, std::nullopt, 1);
  reader.results.AddPart(23, 1);
  reader.results.Add(0x10C0, std::nullopt, 1);
  // The next query starts clean.
  reader.results.Add(0x1100, std::nullopt, 1, true);
  reader.Deliver(1);
  CHECK(reader.output == FakeQueryReader::Output{{0x1000, 0},
                                                 {0x1040, FakeQueryReader::GetSamples(17)},
                                                 {0x1080, std::nullopt},
                                                 {0x10C0, std::nullopt},
                                                 {0x1100, 0}});
}

/**
 * @file        tests/unit/gpu/shared_memory_upload_ranges_test.cpp
 * @brief       The page runs that a shared memory request uploads.
 *
 * @license     BSD 3-Clause License
 *              See LICENSE file in the project root for full license text.
 */

#include "rex_test.h"

#include <utility>
#include <vector>

#include <rex/types.h>

#include "gpu/xenos/shared_memory_upload_ranges.h"

using rex::u32;
using rex::gpu::AppendUploadPageRange;

namespace {

using Runs = std::vector<std::pair<u32, u32>>;

}  // namespace

TEST_CASE("AppendUploadPageRange starts and separates runs", "[gpu]") {
  Runs runs;

  SECTION("adds the first run") {
    AppendUploadPageRange(runs, 10, 3);
    CHECK(runs == Runs{{10, 3}});
  }

  SECTION("ignores an empty run") {
    AppendUploadPageRange(runs, 10, 0);
    CHECK(runs.empty());
  }

  SECTION("keeps a run after a gap separate") {
    AppendUploadPageRange(runs, 10, 3);
    AppendUploadPageRange(runs, 14, 2);
    CHECK(runs == Runs{{10, 3}, {14, 2}});
  }
}

TEST_CASE("AppendUploadPageRange joins runs that touch or share pages", "[gpu]") {
  Runs runs;
  AppendUploadPageRange(runs, 10, 3);  // Pages 10, 11, 12.

  SECTION("joins a run that starts right after the last one") {
    AppendUploadPageRange(runs, 13, 2);
    CHECK(runs == Runs{{10, 5}});
  }

  SECTION("joins a run that starts in the last page of the previous one") {
    // Two byte ranges that end and start in page 12.
    AppendUploadPageRange(runs, 12, 4);
    CHECK(runs == Runs{{10, 6}});
  }

  SECTION("keeps the longer end when the new run lies inside the last one") {
    AppendUploadPageRange(runs, 11, 1);
    CHECK(runs == Runs{{10, 3}});
  }

  SECTION("joins a run that starts at the same page") {
    AppendUploadPageRange(runs, 10, 5);
    CHECK(runs == Runs{{10, 5}});
  }

  SECTION("only looks at the last run") {
    AppendUploadPageRange(runs, 20, 2);
    AppendUploadPageRange(runs, 21, 3);
    CHECK(runs == Runs{{10, 3}, {20, 4}});
  }
}

TEST_CASE("AppendUploadPageRange gives runs with no page twice", "[gpu]") {
  // Pages of four byte ranges sorted by start, as RequestRanges produces them:
  // the second and third share page 7, the third and fourth page 9.
  Runs runs;
  AppendUploadPageRange(runs, 1, 2);
  AppendUploadPageRange(runs, 5, 3);
  AppendUploadPageRange(runs, 7, 3);
  AppendUploadPageRange(runs, 9, 1);

  REQUIRE(runs == Runs{{1, 2}, {5, 5}});
  for (size_t i = 1; i < runs.size(); ++i) {
    CHECK(runs[i - 1].first + runs[i - 1].second < runs[i].first);
  }
}

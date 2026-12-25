/**
 * @file        tests/unit/gpu/frame_schedule_test.cpp
 *
 * @copyright   Copyright (c) 2026 Tom Clay <tomc@tctechstuff.com>
 *              All rights reserved.
 *
 * @license     BSD 3-Clause License
 *              See LICENSE file in the project root for full license text.
 */

#include "rex_test.h"

#include <chrono>

#include "gpu/frame_schedule.h"

using namespace std::chrono_literals;
using rex::gpu::GetNextFrameTime;

namespace {

using TimePoint = std::chrono::steady_clock::time_point;

constexpr TimePoint kStart{1h};

}  // namespace

REX_TEST_CASE("Late wake ups do not lower the average frame rate", "[gpu]") {
  TimePoint due = kStart;
  TimePoint now = kStart;
  for (int frame = 0; frame < 100; ++frame) {
    due = GetNextFrameTime(due, 100.0, now);
    now = due + 1ms;
  }
  CHECK(due == kStart + 1s);
}

REX_TEST_CASE("A frame less than one period late keeps the schedule", "[gpu]") {
  CHECK(GetNextFrameTime(kStart, 100.0, kStart + 15ms) == kStart + 10ms);
}

REX_TEST_CASE("A frame more than one period late starts the schedule over", "[gpu]") {
  const TimePoint now = kStart + 500ms;
  const TimePoint due = GetNextFrameTime(kStart, 100.0, now);
  CHECK(due == now);
  CHECK(GetNextFrameTime(due, 100.0, now) == now + 10ms);
}

/**
 * @file        tests/unit/kernel/timeout_test.cpp
 *
 * @copyright   Copyright (c) 2026 Tom Clay <tomc@tctechstuff.com>
 *              All rights reserved.
 *
 * @license     BSD 3-Clause License
 *              See LICENSE file in the project root for full license text.
 */

#include "rex_test.h"

#include <chrono>
#include <limits>

#include <rex/chrono.h>
#include <rex/kernel/object/object.h>

using namespace std::chrono_literals;

REX_TEST_CASE("A zero timeout stays a poll", "[kernel][timeout]") {
  REQUIRE(rex::kernel::TimeoutFromTicks(0) == 0ms);
}

REX_TEST_CASE("A relative timeout rounds up to a whole millisecond", "[kernel][timeout]") {
  REQUIRE(rex::kernel::TimeoutFromTicks(-1) == 1ms);
  REQUIRE(rex::kernel::TimeoutFromTicks(-5000) == 1ms);
  REQUIRE(rex::kernel::TimeoutFromTicks(-10000) == 1ms);
  REQUIRE(rex::kernel::TimeoutFromTicks(-10001) == 2ms);
  REQUIRE(rex::kernel::TimeoutFromTicks(-1000000) == 100ms);
}

REX_TEST_CASE("An absolute timeout ends at its system time", "[kernel][timeout]") {
  const i64 now = static_cast<i64>(rex::Clock::QueryGuestSystemTime());
  REQUIRE(rex::kernel::TimeoutFromTicks(1) == 0ms);
  REQUIRE(rex::kernel::TimeoutFromTicks(now) == 0ms);
  const auto timeout = rex::kernel::TimeoutFromTicks(now + i64{600} * 10000000);
  REQUIRE(timeout > 0ms);
  REQUIRE(timeout <= 600s);
}

REX_TEST_CASE("The longest timeouts stay finite", "[kernel][timeout]") {
  REQUIRE(rex::kernel::TimeoutFromTicks(std::numeric_limits<i64>::min()) == 0xFFFFFFFEms);
  REQUIRE(rex::kernel::TimeoutFromTicks(std::numeric_limits<i64>::max()) == 0xFFFFFFFEms);
}

REX_TEST_CASE("A delay interval keeps its precision below a millisecond", "[kernel][timeout]") {
  using namespace std::chrono_literals;
  REQUIRE(rex::kernel::DelayFromTicks(0) == 0us);
  REQUIRE(rex::kernel::DelayFromTicks(-1) == 1us);
  REQUIRE(rex::kernel::DelayFromTicks(-10) == 1us);
  REQUIRE(rex::kernel::DelayFromTicks(-11) == 2us);
  REQUIRE(rex::kernel::DelayFromTicks(-5000) == 500us);
  REQUIRE(rex::kernel::DelayFromTicks(-15000) == 1500us);
}

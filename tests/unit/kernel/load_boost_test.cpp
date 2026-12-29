/**
 * @file        tests/unit/kernel/load_boost_test.cpp
 *
 * @license     BSD 3-Clause License
 *              See LICENSE file in the project root for full license text.
 */

#include "rex_test.h"

#include <algorithm>
#include <chrono>
#include <string>
#include <vector>

#include <rex/logging/logger.h>

#include "base/app_harness.h"
#include "kernel/load_boost.h"

using namespace std::chrono_literals;
using rex::f64;
using rex::u64;
using rex::kernel::LoadBoostPolicy;

namespace {

constexpr u64 kMiB = 1024 * 1024;
constexpr auto kStep = 50ms;

/** Drives a policy with made up time. */
struct Title {
  LoadBoostPolicy policy{};
  LoadBoostPolicy::Config config{};
  LoadBoostPolicy::Sample sample{.now = LoadBoostPolicy::TimePoint{} + 1h};

  /** Runs for a time and returns the scalar at the end. */
  f64 Run(std::chrono::milliseconds time, u64 mib_per_second, f64 sleep_share, bool swaps) {
    f64 scalar = 0.0;
    for (auto passed = 0ms; passed < time; passed += kStep) {
      sample.now += kStep;
      sample.read_bytes += mib_per_second * kMiB * kStep.count() / 1000;
      sample.slept +=
          std::chrono::duration_cast<std::chrono::steady_clock::duration>(kStep * sleep_share);
      if (swaps) {
        sample.last_swap = sample.now;
      }
      scalar = policy.Update(sample, config);
    }
    return scalar;
  }
};

/** Drops the lines a boost logs with the app, so that no later test finds them in its sink. */
struct LogSession {
  rex::test::HarnessApp app;
  rex::log::LogCaptureSink sink;
  rex::ScopeGuard sink_guard;
  LogSession() {
    REQUIRE(app.Start());
    sink_guard = REX_LOGGER().AddSink(sink);
  }
  ~LogSession() {
    sink_guard.Reset();
    app.Finish();
  }

  /** Counts the lines that hold a text. */
  long Count(const std::string& text) {
    std::vector<rex::log::CapturedMessage> entries;
    sink.CopySince(0, entries);
    return static_cast<long>(std::ranges::count_if(
        entries, [&](const auto& entry) { return entry.text.find(text) != std::string::npos; }));
  }
};

}  // namespace

REX_TEST_CASE("Guest time runs at normal speed outside a load", "[kernel][load_boost]") {
  Title title;
  CHECK(title.Run(10s, 0, 1.0, true) == 1.0);
  CHECK(title.Run(5s, 0, 1.0, false) == 1.0);
  CHECK(title.Run(5s, 10, 0.0, true) == 1.0);
}

REX_TEST_CASE("A load whose thread sleeps gets the idle boost until it reads again",
              "[kernel][load_boost]") {
  LogSession session;
  Title title;
  CHECK(title.Run(2s, 100, 0.9, true) == 1.0);
  CHECK(title.Run(1s, 0, 0.9, true) == 16.0);
  CHECK(title.Run(1s, 100, 0.9, true) == 1.0);
  CHECK(title.Run(1s, 0, 0.9, true) == 16.0);
  CHECK(title.Run(1s, 0, 0.1, true) == 1.0);
}

REX_TEST_CASE("The idle boost ends 30 seconds into a load", "[kernel][load_boost]") {
  LogSession session;
  Title title;
  title.Run(32s, 100, 0.0, true);
  CHECK(title.Run(1s, 0, 0.9, true) == 1.0);
}

REX_TEST_CASE("A load that swaps no frame gets the stall boost until the next swap",
              "[kernel][load_boost]") {
  LogSession session;
  Title title;
  title.Run(2s, 100, 0.0, true);
  CHECK(title.Run(200ms, 0, 0.0, false) == 1.0);
  CHECK(title.Run(200ms, 0, 0.0, false) == 8.0);
  CHECK(title.Run(50ms, 0, 0.0, true) == 1.0);
}

REX_TEST_CASE("A boost gives up after 15 seconds", "[kernel][load_boost]") {
  LogSession session;
  Title title;
  title.Run(2s, 100, 0.0, true);
  CHECK(title.Run(14s, 0, 0.0, false) == 8.0);
  CHECK(title.Run(3s, 0, 0.0, false) == 1.0);
}

REX_TEST_CASE("A boost of 1 is off", "[kernel][load_boost]") {
  Title title{.config = {.idle_boost = 1.0, .stall_boost = 1.0}};
  title.Run(2s, 100, 0.9, true);
  CHECK(title.Run(1s, 0, 0.9, true) == 1.0);
  CHECK(title.Run(1s, 0, 0.0, false) == 1.0);
}

REX_TEST_CASE("A stop in the middle of a boost returns to normal speed", "[kernel][load_boost]") {
  LogSession session;
  Title title;
  title.Run(2s, 100, 0.9, true);
  REQUIRE(title.Run(1s, 0, 0.9, true) == 16.0);
  title.policy.Stop(title.sample.now);
  CHECK(title.Run(5s, 0, 0.9, true) == 1.0);
  title.Run(2s, 100, 0.9, true);
  CHECK(title.Run(1s, 0, 0.9, true) == 16.0);
}

REX_TEST_CASE("Setting a boost to 1 ends the one that runs", "[kernel][load_boost]") {
  LogSession session;
  Title title;
  title.Run(2s, 100, 0.9, true);
  REQUIRE(title.Run(1s, 0, 0.9, true) == 16.0);
  title.config.idle_boost = 1.0;
  CHECK(title.Run(kStep, 0, 0.9, true) == 1.0);
  REQUIRE(title.Run(400ms, 0, 0.0, false) == 8.0);
  title.config.stall_boost = 1.0;
  CHECK(title.Run(kStep, 0, 0.0, false) == 1.0);
}

REX_TEST_CASE("The limits of the boosts follow their settings", "[kernel][load_boost]") {
  LogSession session;
  Title title;
  title.config.idle_boost_window = 2s;
  title.config.stall_boost_max = 3s;
  title.Run(4s, 100, 0.0, true);
  CHECK(title.Run(1s, 0, 0.9, true) == 1.0);
  CHECK(title.Run(2s, 0, 0.0, false) == 8.0);
  CHECK(title.Run(2s, 0, 0.0, false) == 1.0);
}

REX_TEST_CASE("The load timer logs a load from its first read to its last",
              "[kernel][load_boost]") {
  LogSession session;
  Title title;
  title.config = {.idle_boost = 1.0, .stall_boost = 1.0, .log_progress = true};
  title.Run(3s, 0, 0.0, true);
  title.Run(6s, 100, 0.0, true);
  CHECK(session.Count("[load-timer] #1 START at ") == 1);
  CHECK(session.Count("faster_loading") == 0);
  CHECK(session.Count("[load-timer] #1 ... 5.") == 1);
  CHECK(session.Count("[load-timer] #1 END") == 0);
  title.Run(6s, 0, 0.0, true);
  CHECK(session.Count("[load-timer] #1 END: 6.") == 1);
  CHECK(session.Count("), 600 MB read") == 1);
}

REX_TEST_CASE("The limits of a load follow their settings", "[kernel][load_boost]") {
  LogSession session;
  Title title;
  title.config.load_timer_start_mb = 200;
  title.config.load_timer_quiet = 1s;
  title.Run(3s, 100, 0.0, true);
  CHECK(session.Count("START") == 0);
  title.config.load_timer_start_mb = 50;
  title.Run(1s, 100, 0.0, true);
  CHECK(session.Count("START") == 1);
  CHECK(session.Count("faster_loading: idle_boost=16 stall_boost=8") == 1);
  title.Run(2s, 0, 0.0, true);
  CHECK(session.Count("END") == 1);
}

REX_TEST_CASE("A stall is numbered and logged when asked", "[kernel][load_boost]") {
  LogSession session;
  Title title;
  title.config.diag_stall = 1s;
  title.Run(1s, 0, 0.0, true);
  title.Run(2s, 0, 0.0, false);
  CHECK(title.policy.GetStall() == 1);
  title.Run(kStep, 0, 0.0, true);
  CHECK(title.policy.GetStall() == 0);
  CHECK(session.Count("[stall]") == 0);
  title.config.log_stalls = true;
  title.Run(900ms, 0, 0.0, false);
  CHECK(title.policy.GetStall() == 0);
  title.Run(1s, 0, 0.0, false);
  CHECK(title.policy.GetStall() == 2);
  title.Run(kStep, 0, 0.0, true);
  CHECK(session.Count("[stall] #2 START: no frame presented since ") == 1);
  CHECK(session.Count("(1000 ms ago)") == 1);
  CHECK(session.Count(": 1950 ms without a frame") == 1);
}

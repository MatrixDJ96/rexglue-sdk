/**
 * @file        kernel/load_boost.cpp
 *
 * @license     BSD 3-Clause License
 *              See LICENSE file in the project root for full license text.
 */

#include "kernel/load_boost.h"

#include <algorithm>
#include <numeric>

#include <rex/chrono.h>
#include <rex/platform/thread.h>

#include "kernel/categories.h"

namespace rex::kernel {

namespace {

using namespace std::chrono_literals;

constexpr u64 kMiB = 1024 * 1024;

/** Read within one second, they start a load. */
constexpr u64 kLoadStartBytes = 20 * kMiB;
/** Fewer in a window count as no reading. */
constexpr u64 kReadingBytes = 64 * 1024;
/** Time without reads that ends a load. */
constexpr auto kLoadQuiet = 5s;
/** The load session stays open this long after the last check. */
constexpr auto kLoadSessionTail = 15s;
/** The game thread is idle when it sleeps for this share of a window and reads stay low. */
constexpr f64 kIdleSleepFraction = 0.6;
constexpr f64 kIdleBytesPerSecond = 8.0 * kMiB;
/** Two windows in a row (0.5 s) before switching on. */
constexpr u32 kIdleHits = 2;
/** A gap this long between presented frames is a stall: it starts stall_boost. */
constexpr auto kStallGap = 250ms;
constexpr auto kSamplePeriod = 20ms;

}  // namespace

void LoadBoostPolicy::StartBoost(Boost boost, f64 scalar, TimePoint now) {
  boost_ = boost;
  scalar_ = scalar;
  boost_since_ = now;
}

void LoadBoostPolicy::EndBoost(const char* reason, TimePoint now) {
  if (boost_ == Boost::kNone) {
    return;
  }
  const f64 real_s = std::chrono::duration<f64>(now - boost_since_).count();
  REXKRNL_WARN("[{}] OFF ({}) after {:.2f} s real, {:.2f} s of game time",
               boost_ == Boost::kIdle ? "idle-boost" : "stall-boost", reason, real_s,
               real_s * scalar_);
  boost_ = Boost::kNone;
  scalar_ = 1.0;
}

void LoadBoostPolicy::Stop(TimePoint now) {
  EndBoost("faster_loading off", now);
  const u32 stall_count = stall_count_;
  *this = {};
  stall_count_ = stall_count;
}

void LoadBoostPolicy::UpdateWindow(const Sample& sample, const Config& config) {
  const f64 seconds = std::chrono::duration<f64>(sample.now - window_.now).count();
  const u64 read = sample.read_bytes - window_.read_bytes;
  const f64 slept = std::chrono::duration<f64>(sample.slept - window_.slept).count() / seconds;
  window_ = sample;

  recent_[next_recent_] = read;
  next_recent_ = (next_recent_ + 1) % recent_.size();
  if (!loading_ && std::accumulate(recent_.begin(), recent_.end(), u64{0}) >= kLoadStartBytes) {
    loading_ = true;
    load_start_ = sample.now - recent_.size() * kWindow;
    last_read_ = sample.now;
  }
  if (loading_) {
    if (read >= kReadingBytes) {
      last_read_ = sample.now;
    }
    loading_ = sample.now - last_read_ < kLoadQuiet;
    load_session_until_ = sample.now + kLoadSessionTail;
  }

  // Idle detector (idle_boost).
  const f64 read_mb_s = static_cast<f64>(read) / static_cast<f64>(kMiB) / seconds;
  const bool in_window =
      load_start_ != TimePoint{} && sample.now - load_start_ < config.idle_boost_window;
  const bool reads_low = static_cast<f64>(read) / seconds < kIdleBytesPerSecond;
  const bool idle = slept >= kIdleSleepFraction && reads_low;
  if (in_window && idle && !in_stall_) {
    if (++idle_hits_ >= kIdleHits && boost_ == Boost::kNone && config.idle_boost > 1.0) {
      StartBoost(Boost::kIdle, config.idle_boost, sample.now);
      // Sleeps are counted when they end, so a window can hold more than 100%.
      REXKRNL_WARN(
          "[idle-boost] ON x{:.1f} at +{:.1f} s (GameThread asleep {:.0f}%, reads {:.1f} MB/s)",
          config.idle_boost, std::chrono::duration<f64>(sample.now - load_start_).count(),
          std::min(1.0, slept) * 100.0, read_mb_s);
    }
  } else {
    idle_hits_ = 0;
    if (boost_ == Boost::kIdle) {
      EndBoost(!in_window   ? "window over"
               : !reads_low ? "disk reads started"
               : in_stall_  ? "stall"
                            : "GameThread busy",
               sample.now);
    }
  }
}

f64 LoadBoostPolicy::Update(const Sample& sample, const Config& config) {
  if (!started_) {
    started_ = true;
    window_ = sample;
    return scalar_;
  }
  if ((boost_ == Boost::kIdle && config.idle_boost <= 1.0) ||
      (boost_ == Boost::kStall && config.stall_boost <= 1.0)) {
    EndBoost("turned off", sample.now);
  }
  // Stall detector.
  if (!in_stall_ && sample.last_swap != TimePoint{} && sample.now - sample.last_swap >= kStallGap) {
    in_stall_ = true;
    stall_last_swap_ = sample.last_swap;
    ++stall_count_;
    if (boost_ == Boost::kIdle && config.stall_boost > 1.0) {
      // An idle boost is running; the stall keeps it until the stall ends.
      boost_ = Boost::kStall;
      REXKRNL_WARN("[stall-boost] stall #{} takes over the idle boost", stall_count_);
    } else if (boost_ == Boost::kNone && config.stall_boost > 1.0 &&
               sample.now < load_session_until_) {
      StartBoost(Boost::kStall, config.stall_boost, sample.now);
      REXKRNL_WARN("[stall-boost] ON x{:.1f} for stall #{}", config.stall_boost, stall_count_);
    }
  } else if (in_stall_ && sample.last_swap != stall_last_swap_) {
    in_stall_ = false;
    if (boost_ == Boost::kStall) {
      EndBoost("stall ended", sample.now);
    }
  }
  if (sample.now - window_.now >= kWindow) {
    UpdateWindow(sample, config);
  }
  if (boost_ != Boost::kNone && sample.now - boost_since_ > config.stall_boost_max) {
    EndBoost("time limit", sample.now);
  }
  return scalar_;
}

LoadBoost::LoadBoost(RuntimeSettings& settings)
    : settings_(settings), idle_thread_(settings.idle_boost_thread.Get()) {
  on_change_ = settings.faster_loading.Bind([this](const bool& on) {
    {
      std::lock_guard lock(mutex_);
      on_.store(on, std::memory_order_relaxed);
    }
    wake_.notify_all();
  });
  thread_ = platform::Spawn("Load Boost", [this](const std::stop_token& stop) { Run(stop); });
}

void LoadBoost::Run(const std::stop_token& stop) {
  using SteadyClock = std::chrono::steady_clock;
  f64 applied = 1.0;
  while (!stop.stop_requested()) {
    const auto now = SteadyClock::now();
    f64 scalar = 1.0;
    if (IsActive()) {
      scalar = policy_.Update(
          {
              .now = now,
              .read_bytes = read_bytes_.load(std::memory_order_relaxed),
              .slept = SteadyClock::duration(slept_.load(std::memory_order_relaxed)),
              .last_swap = SteadyClock::time_point(
                  SteadyClock::duration(last_swap_.load(std::memory_order_relaxed))),
          },
          {
              .idle_boost = settings_.idle_boost.Get(),
              .stall_boost = settings_.stall_boost.Get(),
              .idle_boost_window = std::chrono::seconds(settings_.idle_boost_window_s.Get()),
              .stall_boost_max = std::chrono::seconds(settings_.stall_boost_max_s.Get()),
          });
    } else {
      policy_.Stop(now);
      if (applied == 1.0) {
        // Swaps are not noted from here on, and the old one would look like a stall later.
        last_swap_.store(0, std::memory_order_relaxed);
        std::unique_lock lock(mutex_);
        wake_.wait(lock, stop, [this] { return IsActive(); });
        continue;
      }
    }
    if (scalar != applied) {
      Clock::SetGuestTimeScalar(scalar);
      // The clock refuses it while clock.no_scaling is on, so it is tried again.
      if (Clock::GetGuestTimeScalar() == scalar) {
        applied = scalar;
      }
    }
    platform::SleepFor(kSamplePeriod);
  }
  if (applied != 1.0) {
    Clock::SetGuestTimeScalar(1.0);
  }
}

}  // namespace rex::kernel

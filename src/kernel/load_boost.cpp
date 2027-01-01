/**
 * @file        kernel/load_boost.cpp
 *
 * @license     BSD 3-Clause License
 *              See LICENSE file in the project root for full license text.
 */

#include "kernel/load_boost.h"

#include <algorithm>
#include <ctime>
#include <format>
#include <string>

#include <rex/chrono.h>
#include <rex/platform/thread.h>

#include "kernel/categories.h"

namespace rex::kernel {

namespace {

using namespace std::chrono_literals;

constexpr u64 kMiB = 1024 * 1024;

/** Fewer in a window count as no reading. */
constexpr u64 kReadingBytes = 64 * 1024;
/** The load session stays open this long after the last check. */
constexpr auto kLoadSessionTail = 15s;
/** The game thread is idle when it sleeps for this share of a window and reads stay low. */
constexpr f64 kIdleSleepFraction = 0.6;
constexpr f64 kIdleBytesPerSecond = 8.0 * kMiB;
/** Two windows in a row (0.5 s) before switching on. */
constexpr u32 kIdleHits = 2;
constexpr auto kSamplePeriod = 20ms;
constexpr auto kLoadProgressPeriod = 5s;

f64 Seconds(std::chrono::steady_clock::duration time) {
  return std::chrono::duration<f64>(time).count();
}

f64 Megabytes(u64 bytes) {
  return static_cast<f64>(bytes) / static_cast<f64>(kMiB);
}

/** Returns the local time of day some time ago, such as 21:04:05.678. */
std::string WallClock(std::chrono::steady_clock::duration ago) {
  const auto at = std::chrono::time_point_cast<std::chrono::milliseconds>(
      std::chrono::system_clock::now() - ago);
  const std::time_t time = std::chrono::system_clock::to_time_t(at);
  std::tm local{};
#if REX_PLATFORM_WIN32
  localtime_s(&local, &time);
#else
  localtime_r(&time, &local);
#endif
  return std::format("{:02}:{:02}:{:02}.{:03}", local.tm_hour, local.tm_min, local.tm_sec,
                     at.time_since_epoch().count() % 1000);
}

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
  const f64 real_s = Seconds(now - boost_since_);
  REXKRNL_WARN("[{}] OFF ({}) after {:.2f} s real, {:.2f} s of game time",
               boost_ == Boost::kIdle ? "idle-boost" : "stall-boost", reason, real_s,
               real_s * scalar_);
  boost_ = Boost::kNone;
  scalar_ = 1.0;
}

void LoadBoostPolicy::Stop(TimePoint now) {
  EndBoost("faster_loading off", now);
  const u32 stall_count = stall_count_;
  const u32 load_count = load_count_;
  *this = {};
  stall_count_ = stall_count;
  load_count_ = load_count;
}

void LoadBoostPolicy::UpdateLoad(const Sample& sample, u64 read, const Config& config) {
  recent_[next_recent_] = {.start = window_.now, .read = read};
  next_recent_ = (next_recent_ + 1) % recent_.size();
  u64 last_second = 0;
  for (const Window& window : recent_) {
    last_second += window.read;
  }
  if (!loading_) {
    if (last_second < config.load_timer_start_mb * kMiB) {
      return;
    }
    // The load began with the oldest window of the last second that saw reads.
    size_t first = next_recent_;
    while (recent_[first].read == 0) {
      first = (first + 1) % recent_.size();
    }
    loading_ = true;
    ++load_count_;
    load_start_ = recent_[first].start;
    load_start_bytes_ = sample.read_bytes - last_second;
    last_read_ = sample.now;
    last_read_bytes_ = sample.read_bytes;
    last_progress_ = sample.now;
    const bool boosts = config.idle_boost > 1.0 || config.stall_boost > 1.0;
    REXKRNL_WARN("[load-timer] #{} START at {} ({:.1f} MB read in 1 s){}", load_count_,
                 WallClock(sample.now - load_start_), Megabytes(last_second),
                 boosts ? std::format(" faster_loading: idle_boost={} stall_boost={}",
                                      config.idle_boost, config.stall_boost)
                        : std::string());
  } else {
    if (read >= kReadingBytes) {
      last_read_ = sample.now;
      last_read_bytes_ = sample.read_bytes;
    }
    if (config.log_progress && sample.now - last_progress_ >= kLoadProgressPeriod) {
      last_progress_ = sample.now;
      REXKRNL_WARN("[load-timer] #{} ... {:.1f} s so far, {:.0f} MB read", load_count_,
                   Seconds(sample.now - load_start_),
                   Megabytes(sample.read_bytes - load_start_bytes_));
    }
    if (sample.now - last_read_ >= config.load_timer_quiet) {
      loading_ = false;
      REXKRNL_WARN("[load-timer] #{} END: {:.2f} s ({} to {}), {:.0f} MB read", load_count_,
                   Seconds(last_read_ - load_start_), WallClock(sample.now - load_start_),
                   WallClock(sample.now - last_read_),
                   Megabytes(last_read_bytes_ - load_start_bytes_));
    }
  }
  load_session_until_ = sample.now + kLoadSessionTail;
}

void LoadBoostPolicy::UpdateWindow(const Sample& sample, const Config& config) {
  const f64 seconds = Seconds(sample.now - window_.now);
  const u64 read = sample.read_bytes - window_.read_bytes;
  const f64 slept = Seconds(sample.slept - window_.slept) / seconds;
  UpdateLoad(sample, read, config);
  window_ = sample;

  // Idle detector (idle_boost).
  const f64 read_mb_s = Megabytes(read) / seconds;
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
          config.idle_boost, Seconds(sample.now - load_start_), std::min(1.0, slept) * 100.0,
          read_mb_s);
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
  if (!in_stall_ && sample.last_swap != TimePoint{} &&
      sample.now - sample.last_swap >= config.diag_stall) {
    in_stall_ = true;
    stall_last_swap_ = sample.last_swap;
    ++stall_count_;
    if (config.log_stalls) {
      REXKRNL_WARN("[stall] #{} START: no frame presented since {} ({:.0f} ms ago)", stall_count_,
                   WallClock(sample.now - sample.last_swap),
                   Seconds(sample.now - sample.last_swap) * 1000.0);
    }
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
    if (config.log_stalls) {
      REXKRNL_WARN("[stall] #{} END at {}: {:.0f} ms without a frame", stall_count_,
                   WallClock(sample.now - sample.last_swap),
                   Seconds(sample.last_swap - stall_last_swap_) * 1000.0);
    }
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
  on_change_ = Bind(
      [this](const bool& faster_loading, const bool& load_timer, const bool& load_profile) {
        {
          std::lock_guard lock(mutex_);
          on_.store(faster_loading || load_timer || load_profile, std::memory_order_relaxed);
        }
        wake_.notify_all();
      },
      settings.faster_loading, settings.load_timer, settings.diag_load_profile);
  thread_ = platform::Spawn("Load Boost", [this](const std::stop_token& stop) { Run(stop); });
}

void LoadBoost::Run(const std::stop_token& stop) {
  using SteadyClock = std::chrono::steady_clock;
  f64 applied = 1.0;
  while (!stop.stop_requested()) {
    const auto now = SteadyClock::now();
    f64 scalar = 1.0;
    if (IsActive()) {
      const bool boosts = settings_.faster_loading.Get();
      const bool profile = settings_.diag_load_profile.Get();
      scalar = policy_.Update(
          {
              .now = now,
              .read_bytes = read_bytes_.load(std::memory_order_relaxed),
              .slept = SteadyClock::duration(slept_.load(std::memory_order_relaxed)),
              .last_swap = SteadyClock::time_point(
                  SteadyClock::duration(last_swap_.load(std::memory_order_relaxed))),
          },
          {
              .idle_boost = boosts ? settings_.idle_boost.Get() : 1.0,
              .stall_boost = boosts ? settings_.stall_boost.Get() : 1.0,
              .idle_boost_window = std::chrono::seconds(settings_.idle_boost_window_s.Get()),
              .stall_boost_max = std::chrono::seconds(settings_.stall_boost_max_s.Get()),
              .load_timer_start_mb = settings_.load_timer_start_mb.Get(),
              .load_timer_quiet = std::chrono::seconds(settings_.load_timer_quiet_s.Get()),
              .diag_stall = std::chrono::milliseconds(settings_.diag_stall_ms.Get()),
              .log_progress = settings_.load_timer.Get() || profile,
              .log_stalls = profile,
          });
      stall_.store(policy_.GetStall(), std::memory_order_relaxed);
    } else {
      policy_.Stop(now);
      stall_.store(0, std::memory_order_relaxed);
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

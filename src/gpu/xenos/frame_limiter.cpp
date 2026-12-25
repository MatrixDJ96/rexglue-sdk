/**
 * @file        gpu/xenos/frame_limiter.cpp
 *
 * @copyright   Copyright (c) 2026 Tom Clay <tomc@tctechstuff.com>
 *              All rights reserved.
 *
 * @license     BSD 3-Clause License
 *              See LICENSE file in the project root for full license text.
 */

#include "gpu/xenos/frame_limiter.h"

#include <algorithm>

#include <rex/platform/thread.h>

#include "gpu/frame_schedule.h"

#if REX_PLATFORM_WIN32
#include <atomic>
#include <condition_variable>
#include <mutex>
#include <optional>
#include <thread>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <dxgi.h>
#include <windows.h>

#include <wrl/client.h>

#include "gpu/xenos/vblank_pacing.h"
#endif

namespace rex::gpu {

#if REX_PLATFORM_WIN32
// Counts the real vertical blanks of the monitor that shows the game window, on
// its own thread (IDXGIOutput::WaitForVBlank blocks until the next one).
class FrameLimiter::VblankClock {
 public:
  VblankClock() {
    thread_ = std::thread([this] { Run(); });
  }
  ~VblankClock() {
    running_ = false;
    cv_.notify_all();
    if (thread_.joinable())
      thread_.join();
  }
  // True once a vblank has been seen.
  bool ok() const { return ok_.load(); }
  // True if no output could be waited on for a while.
  bool failed() const { return failed_.load(); }
  u64 count() const { return count_.load(); }
  // Smoothed refresh rate measured from the vblanks.
  f64 refresh_hz() const {
    f64 p = period_rep_.load();
    using Period = std::chrono::steady_clock::period;
    return p > 0 ? f64(Period::den) / (f64(Period::num) * p) : 60.0;
  }
  // steady_clock time of the latest vblank.
  std::chrono::steady_clock::time_point last_time() const {
    return std::chrono::steady_clock::time_point(
        std::chrono::steady_clock::duration(last_time_.load()));
  }
  // Waits until the count moves past `seen`; returns the new count (or the
  // unchanged one after the timeout).
  u64 WaitPast(u64 seen, std::chrono::milliseconds timeout) {
    std::unique_lock<std::mutex> lock(mutex_);
    cv_.wait_for(lock, timeout, [&] { return count_.load() != seen || !running_; });
    return count_.load();
  }

 private:
  // The monitor showing the largest visible window of this process.
  static HMONITOR GameMonitor() {
    struct Find {
      DWORD pid;
      HWND best;
      LONG best_area;
    } find{GetCurrentProcessId(), nullptr, 0};
    EnumWindows(
        [](HWND hwnd, LPARAM param) -> BOOL {
          auto* f = reinterpret_cast<Find*>(param);
          DWORD pid = 0;
          GetWindowThreadProcessId(hwnd, &pid);
          RECT r;
          if (pid == f->pid && IsWindowVisible(hwnd) && GetWindowRect(hwnd, &r)) {
            LONG area = (r.right - r.left) * (r.bottom - r.top);
            if (area > f->best_area) {
              f->best = hwnd;
              f->best_area = area;
            }
          }
          return TRUE;
        },
        reinterpret_cast<LPARAM>(&find));
    return find.best ? MonitorFromWindow(find.best, MONITOR_DEFAULTTOPRIMARY)
                     : MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY);
  }
  static Microsoft::WRL::ComPtr<IDXGIOutput> FindOutput(HMONITOR monitor) {
    using CreateFactoryFn = HRESULT(WINAPI*)(REFIID, void**);
    static HMODULE dxgi = LoadLibraryW(L"dxgi.dll");
    if (!dxgi)
      return nullptr;
    auto create = reinterpret_cast<CreateFactoryFn>(GetProcAddress(dxgi, "CreateDXGIFactory1"));
    Microsoft::WRL::ComPtr<IDXGIFactory1> factory;
    if (!create || FAILED(create(__uuidof(IDXGIFactory1), &factory)))
      return nullptr;
    Microsoft::WRL::ComPtr<IDXGIAdapter1> adapter;
    for (UINT a = 0; SUCCEEDED(factory->EnumAdapters1(a, &adapter)); ++a) {
      Microsoft::WRL::ComPtr<IDXGIOutput> output;
      for (UINT o = 0; SUCCEEDED(adapter->EnumOutputs(o, &output)); ++o) {
        DXGI_OUTPUT_DESC desc;
        if (SUCCEEDED(output->GetDesc(&desc)) && desc.Monitor == monitor)
          return output;
      }
    }
    return nullptr;
  }
  void Run() {
    Microsoft::WRL::ComPtr<IDXGIOutput> output;
    HMONITOR monitor = nullptr;
    auto last_lookup = std::chrono::steady_clock::now() - std::chrono::hours(1);
    int failures = 0;
    int short_waits = 0;
    while (running_) {
      auto now = std::chrono::steady_clock::now();
      // Look the monitor up again every few seconds: the window may move to
      // another one. Finding its output can take longer than a refresh, which
      // would then go uncounted, so that is done only when it changed.
      if (!output || now - last_lookup > std::chrono::seconds(3)) {
        last_lookup = now;
        const HMONITOR current = GameMonitor();
        if (!output || current != monitor) {
          auto found = FindOutput(current);
          if (found) {
            output = found;
            monitor = current;
          }
        }
      }
      const auto wait_start = std::chrono::steady_clock::now();
      if (!output || FAILED(output->WaitForVBlank())) {
        output.Reset();
        if (++failures > 20)
          failed_ = true;
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        continue;
      }
      failures = 0;
      // While the display is asleep the wait succeeds at once, without a vblank.
      const bool short_wait =
          std::chrono::steady_clock::now() - wait_start < std::chrono::milliseconds(1);
      short_waits = short_wait ? short_waits + 1 : 0;
      if (short_waits > 5) {
        ok_ = false;
        last_time_ = 0;
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        continue;
      }
      ok_ = true;
      {
        std::lock_guard<std::mutex> lock(mutex_);
        auto now_rep = std::chrono::steady_clock::now().time_since_epoch().count();
        auto prev_rep = last_time_.load();
        if (prev_rep) {
          // Smoothed refresh period, for converting the frame limit to a
          // number of vblanks per swap.
          f64 d = f64(now_rep - prev_rep);
          f64 p = period_rep_.load();
          if (d > 0 && d < 1e9)
            period_rep_ = p > 0 ? p * 0.95 + d * 0.05 : d;
        }
        last_time_ = now_rep;
        ++count_;
      }
      cv_.notify_all();
    }
  }
  std::thread thread_;
  std::atomic<bool> running_{true};
  std::atomic<bool> ok_{false};
  std::atomic<bool> failed_{false};
  std::atomic<u64> count_{0};
  std::atomic<std::chrono::steady_clock::rep> last_time_{0};
  std::atomic<f64> period_rep_{0.0};
  std::mutex mutex_;
  std::condition_variable cv_;
};

bool FrameLimiter::PaceToVblank(f64 frames_per_second, i32 offset_ms, bool exact_only) {
  if (vblank_clock_failed_)
    return false;
  if (!vblank_clock_)
    vblank_clock_ = std::make_unique<VblankClock>();
  if (vblank_clock_->failed()) {
    vblank_clock_.reset();
    vblank_clock_failed_ = true;
    return false;
  }
  if (!vblank_clock_->ok())
    return false;  // Still starting: software clock meanwhile.
  const std::optional<u64> per_swap =
      GetVblanksPerSwap(vblank_clock_->refresh_hz(), frames_per_second, exact_only);
  if (!per_swap)
    return false;
  u64 target = vblank_seen_ + *per_swap;
  u64 count = vblank_clock_->count();
  // Wait until enough vblanks have passed since the last swap; a late frame
  // (they already have) goes through at once. The timeout only guards against
  // a lost output (then the next call falls back or retries).
  for (int i = 0; count < target && i < 8; ++i) {
    count = vblank_clock_->WaitPast(count, std::chrono::milliseconds(100));
  }
  vblank_seen_ = count;
  if (offset_ms > 0) {
    auto deadline = vblank_clock_->last_time() + std::chrono::milliseconds(offset_ms);
    if (Clock::now() < deadline)
      rex::platform::SleepFor(deadline - Clock::now());
  }
  return true;
}
#else
bool FrameLimiter::PaceToVblank(f64, i32, bool) {
  return false;
}
#endif

FrameLimiter::FrameLimiter() = default;

FrameLimiter::~FrameLimiter() = default;

void FrameLimiter::Pace(f64 frames_per_second, bool vblank_sync, i32 vblank_offset_ms, bool vsync) {
  // At least 1 frame per second, so that a shutdown never waits longer than that.
  const f64 limit = frames_per_second > 0.0 ? std::max(frames_per_second, 1.0) : 0.0;
  const bool limit_on_vblank = vblank_sync && limit > 0.0;
  if ((limit_on_vblank && PaceToVblank(limit, vblank_offset_ms, false)) ||
      (vsync && !limit_on_vblank && PaceToVblank(limit, vblank_offset_ms, true))) {
    next_frame_ = Clock::now();
    return;
  }
  const auto now = Clock::now();
  if (limit <= 0.0) {
    next_frame_ = now;
    return;
  }
  next_frame_ = GetNextFrameTime(next_frame_, limit, now);
  if (next_frame_ > now) {
    rex::platform::SleepFor(next_frame_ - now);
  }
}

}  // namespace rex::gpu

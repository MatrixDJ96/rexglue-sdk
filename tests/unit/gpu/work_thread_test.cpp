/**
 * @file        tests/unit/gpu/work_thread_test.cpp
 * @brief       Order, back pressure and shutdown of WorkThread.
 *
 * @license     BSD 3-Clause License
 *              See LICENSE file in the project root for full license text.
 */

#include "rex_test.h"

#include <atomic>
#include <future>
#include <memory>
#include <numeric>
#include <thread>
#include <vector>

#include "gpu/xenos/host/work_thread.h"

namespace {

using Work = std::unique_ptr<int>;

TEST_CASE("WorkThread processes everything in order before it ends", "[gpu]") {
  std::vector<int> processed;
  {
    rex::gpu::WorkThread<Work> thread("Work Test", 4,
                                      [&](Work& work) { processed.push_back(*work); });
    for (int i = 0; i < 1000; ++i) {
      thread.Push(std::make_unique<int>(i));
    }
  }
  std::vector<int> expected(1000);
  std::iota(expected.begin(), expected.end(), 0);
  CHECK(processed == expected);
}

TEST_CASE("WorkThread blocks Push while the queue is full", "[gpu]") {
  std::promise<void> release;
  auto released = release.get_future().share();
  std::promise<void> started;
  std::atomic<bool> pushed = false;
  rex::gpu::WorkThread<Work> thread("Work Test", 1, [&](Work& work) {
    if (*work == 0) {
      started.set_value();
      released.wait();
    }
  });
  thread.Push(std::make_unique<int>(0));
  started.get_future().wait();
  thread.Push(std::make_unique<int>(1));
  std::thread pusher([&] {
    thread.Push(std::make_unique<int>(2));
    pushed = true;
  });
  std::this_thread::sleep_for(std::chrono::milliseconds(50));
  CHECK_FALSE(pushed);
  release.set_value();
  pusher.join();
  CHECK(pushed);
}

TEST_CASE("WorkThread hands processed items back", "[gpu]") {
  rex::gpu::WorkThread<Work> thread("Work Test", 4, [](Work& work) { ++*work; });
  CHECK_FALSE(thread.TakeProcessed());
  thread.Push(std::make_unique<int>(1));
  std::optional<Work> work;
  while (!(work = thread.TakeProcessed())) {
    std::this_thread::yield();
  }
  CHECK(**work == 2);
}

}  // namespace

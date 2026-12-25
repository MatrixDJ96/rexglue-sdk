/**
 * @file        gpu/xenos/host/work_thread.h
 * @brief       A thread that processes work in the order it was pushed
 *
 * @license     BSD 3-Clause License
 *              See LICENSE file in the project root for full license text.
 */

#pragma once

#include <condition_variable>
#include <cstddef>
#include <deque>
#include <functional>
#include <mutex>
#include <optional>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#include <rex/platform/thread.h>
#include <rex/utility.h>

namespace rex::gpu {

/**
 * Processes work on its own thread, one item at a time and in order.
 *
 * @tparam Work Movable item. Processed items are handed back to reuse their storage.
 */
template <typename Work>
class WorkThread : public rex::NonCopyable {
 public:
  /**
   * @param name Thread name shown in debuggers and logs.
   * @param max_queued Items that may wait before Push blocks.
   * @param process Called on the thread for every item.
   */
  WorkThread(std::string_view name, size_t max_queued, std::function<void(Work&)> process)
      : max_queued_(max_queued),
        process_(std::move(process)),
        thread_(platform::Spawn(name, [this](const std::stop_token&) { Run(); })) {}

  /** Processes everything pushed before ending the thread. */
  ~WorkThread() {
    {
      std::lock_guard lock(mutex_);
      stopping_ = true;
    }
    pushed_.notify_one();
    thread_.join();
  }

  /** Queues an item, waiting for the thread while max_queued items wait. */
  void Push(Work work) {
    {
      std::unique_lock lock(mutex_);
      taken_.wait(lock, [this] { return queue_.size() < max_queued_; });
      queue_.push_back(std::move(work));
    }
    pushed_.notify_one();
  }

  /** @return An item that has been processed, or nullopt when there is none. */
  std::optional<Work> TakeProcessed() {
    std::lock_guard lock(mutex_);
    if (processed_.empty()) {
      return std::nullopt;
    }
    std::optional<Work> work(std::move(processed_.back()));
    processed_.pop_back();
    return work;
  }

 private:
  void Run() {
    std::unique_lock lock(mutex_);
    while (true) {
      pushed_.wait(lock, [this] { return stopping_ || !queue_.empty(); });
      if (queue_.empty()) {
        return;
      }
      Work work = std::move(queue_.front());
      queue_.pop_front();
      lock.unlock();
      taken_.notify_one();
      process_(work);
      lock.lock();
      processed_.push_back(std::move(work));
    }
  }

  const size_t max_queued_;
  const std::function<void(Work&)> process_;
  std::mutex mutex_;
  std::condition_variable pushed_;
  std::condition_variable taken_;
  std::deque<Work> queue_;
  std::vector<Work> processed_;
  bool stopping_ = false;
  /** Last, so that it starts after the members it uses. */
  std::jthread thread_;
};

}  // namespace rex::gpu

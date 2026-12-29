/**
 * @file        gpu/xenos/occlusion_query_ring.h
 * @brief       Host occlusion queries of a submission, and which guest record gets their results.
 *
 * @license     BSD 3-Clause License
 *              See LICENSE file in the project root for full license text.
 */
#pragma once

#include <algorithm>
#include <array>
#include <deque>
#include <optional>

#include <rex/types.h>
#include <rex/xenos/state.h>

namespace rex::gpu {

/**
 * Queries are taken from blocks of the pool, one block per submission that uses queries, reset
 * (outside a render pass) when the block is taken. Needs no device.
 */
class OcclusionQueryRing {
 public:
  static constexpr u32 kBlockCount = 32;
  static constexpr u32 kBlockSize = 256;
  static constexpr u32 kQueryCount = kBlockCount * kBlockSize;

  /** Takes a query of the block of the submission, or nullopt when it has no block or no query. */
  std::optional<u32> Take(u64 submission) {
    if (block_submissions_[block_] != submission || block_used_ >= kBlockSize) {
      return std::nullopt;
    }
    return block_ * kBlockSize + block_used_++;
  }

  /**
   * Gives the submission the next block, which the caller must reset before a query of it begins.
   *
   * @param submission The submission being recorded, above 0.
   * @param completed_submission The last submission the GPU has completed.
   * @return The first query of the block, or nullopt when its previous queries are still in flight.
   */
  std::optional<u32> StartBlock(u64 submission, u64 completed_submission) {
    const u32 next = (block_ + 1) % kBlockCount;
    if (block_submissions_[next] > completed_submission) {
      return std::nullopt;
    }
    block_ = next;
    block_used_ = 0;
    block_submissions_[next] = submission;
    return next * kBlockSize;
  }

 private:
  /** The submission each block was last given to, 0 for none. */
  std::array<u64, kBlockCount> block_submissions_{};
  u32 block_ = 0;
  u32 block_used_ = 0;
};

/**
 * Reports whether an occlusion query event is the end of a query. Direct3D marks the end record as
 * unfinished, but with predicated tiling it has one pair of records per tile and marks only the end
 * of the last tile. The begin record follows the end record in each pair.
 *
 * @param address The record the event writes.
 * @param marked True when the record holds the unfinished mark.
 * @param open_begin_address The begin record of the open query, if one is open.
 */
constexpr bool IsOcclusionQueryEnd(u32 address, bool marked,
                                   std::optional<u32> open_begin_address) {
  return marked ||
         (open_begin_address && *open_begin_address == address + sizeof(xenos::DepthSampleCounts));
}

/** The open occlusion query of the guest. */
enum class OcclusionQueryState : u8 {
  /** No guest query is open. */
  kNone,
  /** The next draw begins a host query. */
  kWaitingForDraw,
  /** A host query is active. */
  kMeasuring,
  /** Can't be measured (a draw was skipped, no free host query): reported as visible. */
  kUnmeasurable,
};

/**
 * The results of ended queries that wait for the GPU. They leave in the order the queries ended,
 * as Direct3D adds up the records of all tiles once the last one is written.
 *
 * A guest query that goes on over the end of a render pass or a submission has a host query for
 * each part. Its record gets their sum once the GPU has completed the last part.
 */
class PendingOcclusionResults {
 public:
  /** The most host queries read at once. */
  static constexpr u32 kMaxReadQueries = 64;

  /** Adds a host query that ended before the open guest query, which Add or Abandon closes. */
  void AddPart(u32 host_query, u64 submission) {
    entries_.push_back({std::nullopt, host_query, submission, false, guest_query_});
  }

  /** Drops the parts of the open guest query, which has no end. */
  void Abandon() { ++guest_query_; }

  /**
   * Adds the result of a query that ended. It replaces an older one of the same record, which must
   * not overwrite the mark of the new query.
   *
   * @param host_query The host query of the last part, or nullopt without one.
   * @param submission The submission with the host query, unused without one.
   * @param nothing_drawn Without a host query, true when no draw came since the begin or the last
   *                      part. False for a query that was not measured, which counts as visible
   *                      whatever its parts are.
   */
  void Add(u32 address, std::optional<u32> host_query, u64 submission, bool nothing_drawn = false) {
    std::erase_if(entries_, [address](const Entry& entry) { return entry.address == address; });
    if (!host_query) {
      submission = entries_.empty() ? 0 : entries_.back().submission;
    }
    entries_.push_back({address, host_query, submission, nothing_drawn, guest_query_++});
    last_submission_ = submission;
  }

  /**
   * Takes the results whose submissions the GPU has completed.
   *
   * @param read bool(u32 first, u32 count, u64* samples), reads consecutive host queries of one
   *             submission. Called again for each of them when it fails.
   * @param deliver void(u32 address, std::optional<u64> samples), without samples for a query that
   *                counts as visible.
   */
  template <typename Read, typename Deliver>
  void DeliverCompleted(u64 completed_submission, Read&& read, Deliver&& deliver) {
    std::array<u64, kMaxReadQueries> samples{};
    while (!entries_.empty() && entries_.front().submission <= completed_submission) {
      const Entry first = entries_.front();
      u32 count = 1;
      while (first.host_query && count < kMaxReadQueries && count < entries_.size() &&
             entries_[count].submission == first.submission &&
             entries_[count].host_query == *first.host_query + count) {
        ++count;
      }
      const bool all_read = first.host_query && read(*first.host_query, count, samples.data());
      for (u32 i = 0; i < count; ++i) {
        const Entry entry = entries_.front();
        entries_.pop_front();
        if (sum_guest_query_ != entry.guest_query) {
          sum_guest_query_ = entry.guest_query;
          sum_ = 0;
        }
        if (entry.host_query) {
          if (all_read || (count > 1 && read(*entry.host_query, 1, &samples[i]))) {
            if (sum_) {
              *sum_ += std::min(samples[i], UINT64_MAX - *sum_);
            }
          } else {
            sum_.reset();
          }
        } else if (!entry.nothing_drawn) {
          sum_.reset();
        }
        if (entry.address) {
          deliver(*entry.address, sum_);
        }
      }
    }
  }

  bool IsEmpty() const { return entries_.empty(); }
  /** The submission the newest result waits for, 0 for none. */
  u64 GetLastSubmission() const { return last_submission_; }

 private:
  struct Entry {
    /** The record that gets the result, or nullopt for a part that is not the last. */
    std::optional<u32> address;
    std::optional<u32> host_query;
    u64 submission = 0;
    bool nothing_drawn = false;
    u64 guest_query = 0;
  };

  std::deque<Entry> entries_;
  /** Tells the parts of the open guest query from those of the others. */
  u64 guest_query_ = 0;
  u64 last_submission_ = 0;
  /** The samples of the parts of sum_guest_query_ read so far, nullopt once one is missing. */
  std::optional<u64> sum_ = 0;
  u64 sum_guest_query_ = 0;
};

/**
 * Converts host samples to guest samples at a draw resolution scale. Any sample that passed leaves
 * at least 1, so a visible object is never reported as hidden.
 */
constexpr u64 OcclusionSamplesToGuest(u64 samples, u64 resolution_scale_area) {
  return samples == 0
             ? 0
             : std::max(samples / resolution_scale_area +
                            (samples % resolution_scale_area >= (resolution_scale_area + 1) / 2),
                        u64{1});
}

}  // namespace rex::gpu

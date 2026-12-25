/**
 * @file        gpu/xenos/occlusion_query_ring.h
 * @brief       Host occlusion queries of a submission, and which guest record gets their results.
 *
 * @copyright   Copyright (c) 2026 Tom Clay <tomc@tctechstuff.com>
 *              All rights reserved.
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

/**
 * The results of ended queries that wait for the GPU. They leave in the order the queries ended,
 * as Direct3D adds up the records of all tiles once the last one is written.
 */
class PendingOcclusionResults {
 public:
  struct Result {
    u32 address = 0;
    /** The host query, or nullopt for a query that was not measured and counts as visible. */
    std::optional<u32> host_query;
    u64 submission = 0;
    /** True for a query with no host query because no draw came: 0 samples. */
    bool nothing_drawn = false;
  };

  /**
   * Adds the result of a query that ended. It replaces an older one of the same record, which must
   * not overwrite the mark of the new query.
   *
   * @param submission The submission with the host query, unused without one.
   * @param nothing_drawn True when no draw came between the begin and the end.
   */
  void Add(u32 address, std::optional<u32> host_query, u64 submission, bool nothing_drawn = false) {
    std::erase_if(results_, [address](const Result& result) { return result.address == address; });
    if (!host_query) {
      submission = results_.empty() ? 0 : results_.back().submission;
    }
    results_.push_back({address, host_query, submission, nothing_drawn});
  }

  /** Takes the oldest result if the GPU has completed its submission. */
  std::optional<Result> TakeCompleted(u64 completed_submission) {
    if (results_.empty() || results_.front().submission > completed_submission) {
      return std::nullopt;
    }
    const Result result = results_.front();
    results_.pop_front();
    return result;
  }

  bool IsEmpty() const { return results_.empty(); }
  /** The submission of the newest result. Requires one. */
  u64 GetLastSubmission() const { return results_.back().submission; }

 private:
  std::deque<Result> results_;
};

/**
 * Converts host samples to guest samples at a draw resolution scale. Any sample that passed leaves
 * at least 1, so a visible object is never reported as hidden.
 */
constexpr u64 OcclusionSamplesToGuest(u64 samples, u64 resolution_scale_area) {
  return samples == 0
             ? 0
             : std::max((samples + (resolution_scale_area >> 1)) / resolution_scale_area, u64{1});
}

}  // namespace rex::gpu

/**
 * @file        gpu/xenos/shared_memory_upload_ranges.h
 * @brief       Builds the list of page runs that SharedMemory::RequestRanges uploads
 *
 * @license     BSD 3-Clause License
 *              See LICENSE file in the project root for full license text.
 *
 * Adapted from NSA88's Fable II Vulkan work (himdo/Fable-2-Recomp#301).
 */

#pragma once

#include <algorithm>
#include <utility>
#include <vector>

#include <rex/types.h>

namespace rex::gpu {

/**
 * Adds a page run to runs, joined with the last one if they touch or overlap. page_start must not
 * be below the start of the last run.
 *
 * Two merged byte ranges can still share a page, when one ends in it and the next starts later in
 * it. Kept apart, the runs would copy that page twice, and vkCmdCopyBuffer forbids overlapping
 * destinations.
 */
inline void AppendUploadPageRange(std::vector<std::pair<u32, u32>>& runs, u32 page_start,
                                  u32 page_count) {
  if (!page_count) {
    return;
  }
  if (!runs.empty()) {
    std::pair<u32, u32>& last = runs.back();
    const u32 last_end = last.first + last.second;
    if (page_start <= last_end) {
      last.second = std::max(last_end, page_start + page_count) - last.first;
      return;
    }
  }
  runs.emplace_back(page_start, page_count);
}

}  // namespace rex::gpu

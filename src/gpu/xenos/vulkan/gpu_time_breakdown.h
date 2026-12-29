/**
 * @file        gpu/xenos/vulkan/gpu_time_breakdown.h
 * @brief       GPU time per kind of work, for the [guest-fps] line of the log.
 *
 * @license     BSD 3-Clause License
 *              See LICENSE file in the project root for full license text.
 */

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <format>
#include <iterator>
#include <string>

#include <rex/types.h>

namespace rex::gpu::vulkan {

enum class GPUTimeCategory : u8 {
  kOther,
  kDraw,
  kTessellation,
  kMemexport,
  kRenderTarget,
  kResolveDump,
  kResolve,
  kResolveClear,
  kTextureLoad,
  kUpload,
  kCount,
};

/**
 * The timestamp queries of one submission: one at its start, one before the first command of each
 * different category, and one at its end.
 */
struct GPUTimestampSlot {
  static constexpr u32 kQueryCount = 1024;

  u32 first_query = 0;
  u32 count = 0; /**< Queries written. */
  /** The category of the time after each query. */
  std::array<u8, kQueryCount> categories;
};

/** Adds up the time between the timestamps of completed submissions, by category. */
class GPUTimeBreakdown {
 public:
  /** A longer interval is implausible and is left out. */
  static constexpr f64 kMaxPlausibleNs = 10.0e9;

  /**
   * @param ticks The results of the slot's queries.
   * @param valid_bits Bits of a timestamp the queue writes.
   * @param period_ns Nanoseconds per tick.
   */
  void Add(const GPUTimestampSlot& slot, const u64* ticks, u32 valid_bits, f64 period_ns) {
    const u64 mask = valid_bits >= 64 ? UINT64_MAX : (u64{1} << valid_bits) - 1;
    for (u32 i = 0; i + 1 < slot.count; ++i) {
      const f64 ns = static_cast<f64>((ticks[i + 1] - ticks[i]) & mask) * period_ns;
      if (ns <= kMaxPlausibleNs && slot.categories[i] < category_ns_.size()) {
        category_ns_[slot.categories[i]] += ns;
      }
    }
  }

  /** Returns the GPU time part of the [guest-fps] line and begins again from zero. */
  std::string TakeReport(u32 frames) {
    static constexpr const char* kCategoryNames[] = {"other",
                                                     "draws",
                                                     "tessellated draws",
                                                     "memexport draws",
                                                     "render target copies",
                                                     "resolve dumps",
                                                     "resolve copies",
                                                     "resolve clears",
                                                     "texture loads",
                                                     "uploads"};
    static_assert(std::size(kCategoryNames) == static_cast<size_t>(GPUTimeCategory::kCount));
    f64 total_ns = 0.0;
    for (f64 ns : category_ns_) {
      total_ns += ns;
    }
    const auto ms_per_frame = [frames](f64 ns) { return ns / 1e6 / frames; };
    std::string report = std::format("; GPU work {:.1f} ms per frame (", ms_per_frame(total_ns));
    for (size_t i = 0; i < category_ns_.size(); ++i) {
      report += std::format("{}{} {:.1f}", i ? ", " : "", kCategoryNames[i],
                            ms_per_frame(category_ns_[i]));
    }
    report += ")";
    category_ns_ = {};
    return report;
  }

 private:
  std::array<f64, static_cast<size_t>(GPUTimeCategory::kCount)> category_ns_{};
};

}  // namespace rex::gpu::vulkan

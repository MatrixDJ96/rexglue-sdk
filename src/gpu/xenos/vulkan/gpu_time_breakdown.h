/**
 * @file        gpu/xenos/vulkan/gpu_time_breakdown.h
 * @brief       GPU time per kind of work, for the [guest-fps] line of the log.
 *
 * @license     BSD 3-Clause License
 *              See LICENSE file in the project root for full license text.
 */

#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <format>
#include <functional>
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
  /** Plain draws of GPUTimeBreakdown::Pass 0, the other passes follow. */
  kFirstPass = 16,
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
  /**
   * The render targets of a draw. The EDRAM bases are left out, because passes of one kind, such as
   * shadow cascades, use several.
   */
  struct Pass {
    u32 surface_pitch = 0;
    u8 samples_log2 = 0;
    i8 color_format = -1; /**< Of render target 0, or -1. */
    i8 depth_format = -1; /**< Or -1. */

    bool operator==(const Pass&) const = default;
  };

  /** A longer interval is implausible and is left out. */
  static constexpr f64 kMaxPlausibleNs = 10.0e9;

  /** Counts a plain draw and returns the category of its pass. */
  GPUTimeCategory AddPassDraw(const Pass& pass) {
    if (last_pass_ >= pass_count_ || passes_[last_pass_].pass != pass) {
      last_pass_ = 0;
      while (last_pass_ < pass_count_ && passes_[last_pass_].pass != pass) {
        ++last_pass_;
      }
      if (last_pass_ == pass_count_) {
        // The last entry takes every pass beyond the others.
        last_pass_ = std::min<size_t>(last_pass_, passes_.size() - 1);
        pass_count_ = last_pass_ + 1;
        passes_[last_pass_].pass = pass;
        passes_[last_pass_].is_rest = last_pass_ == passes_.size() - 1;
      }
    }
    ++passes_[last_pass_].draws;
    return static_cast<GPUTimeCategory>(static_cast<size_t>(GPUTimeCategory::kFirstPass) +
                                        last_pass_);
  }

  /**
   * @param ticks The results of the slot's queries.
   * @param valid_bits Bits of a timestamp the queue writes.
   * @param period_ns Nanoseconds per tick.
   */
  void Add(const GPUTimestampSlot& slot, const u64* ticks, u32 valid_bits, f64 period_ns) {
    const u64 mask = valid_bits >= 64 ? UINT64_MAX : (u64{1} << valid_bits) - 1;
    for (u32 i = 0; i + 1 < slot.count; ++i) {
      const f64 ns = static_cast<f64>((ticks[i + 1] - ticks[i]) & mask) * period_ns;
      if (ns > kMaxPlausibleNs) {
        continue;
      }
      const size_t category = slot.categories[i];
      constexpr size_t kFirstPass = static_cast<size_t>(GPUTimeCategory::kFirstPass);
      if (category < category_ns_.size()) {
        category_ns_[category] += ns;
      } else if (category >= kFirstPass) {
        category_ns_[static_cast<size_t>(GPUTimeCategory::kDraw)] += ns;
        passes_[category - kFirstPass].ns += ns;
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

    std::ranges::sort(passes_.begin(), passes_.begin() + pass_count_, std::ranges::greater{},
                      &PassTime::ns);
    for (size_t i = 0; i < pass_count_ && i < 12; ++i) {
      const PassTime& time = passes_[i];
      report +=
          std::format("{} [{}] {:.2f} {}",
                      i ? " |" : "\n         GPU draws by render targets (ms, draws per frame):",
                      GetPassName(time), ms_per_frame(time.ns),
                      static_cast<u64>(static_cast<f64>(time.draws) / frames + 0.5));
    }
    // Fresh for each report, so the passes of earlier scenes don't fill the table. The time of the
    // submissions not completed yet, up to a few frames, lands in the new entries.
    passes_ = {};
    pass_count_ = 0;
    return report;
  }

 private:
  struct PassTime {
    Pass pass;
    bool is_rest = false;
    u64 draws = 0;
    f64 ns = 0.0;
  };

  static std::string GetPassName(const PassTime& time) {
    if (time.is_rest) {
      return "all others";
    }
    const Pass& pass = time.pass;
    std::string name = std::format("pitch {} {}x", pass.surface_pitch, 1u << pass.samples_log2);
    if (pass.color_format >= 0) {
      name += std::format(" c{}", int{pass.color_format});
    }
    if (pass.depth_format >= 0) {
      name += std::format(" d{}", int{pass.depth_format});
    }
    return name;
  }

  std::array<f64, static_cast<size_t>(GPUTimeCategory::kCount)> category_ns_{};
  std::array<PassTime, 40> passes_{};
  size_t pass_count_ = 0;
  size_t last_pass_ = 0;
};

}  // namespace rex::gpu::vulkan

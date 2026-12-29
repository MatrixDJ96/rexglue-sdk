/**
 * @file        gpu/xenos/frame_dump.cpp
 *
 * @license     BSD 3-Clause License
 *              See LICENSE file in the project root for full license text.
 */

#include "gpu/xenos/frame_dump.h"

#include <ctime>
#include <filesystem>
#include <format>
#include <fstream>

#include <rex/logging/log_category.h>
#include <rex/platform.h>
#include <rex/platform/file.h>
#include <rex/xenos/format.h>
#include <rex/xenos/state.h>
#include "gpu/xenos/draw_state.h"

namespace rex::gpu {

namespace {

constexpr FrameDump::Clock::duration kInterval = std::chrono::seconds(20);
constexpr u32 kMaxCaptures = 40;

std::string GetLocalTimeText() {
  const std::time_t time = std::time(nullptr);
  std::tm local{};
#if REX_PLATFORM_WIN32
  localtime_s(&local, &time);
#else
  localtime_r(&time, &local);
#endif
  return std::format("{:02}:{:02}:{:02}", local.tm_hour, local.tm_min, local.tm_sec);
}

}  // namespace

void FrameDump::FlushRun() {
  if (!run_draws_) {
    return;
  }
  const auto optional_count = [](u32 count, const char* name) {
    return count ? std::format(", {} {}", count, name) : std::string();
  };
  text_ += std::format(
      "    {} draws ({} vertices{}{}), window offset {},{}, scissor {},{}-{},{}{}, bin select "
      "{:016X} mask {:016X}, first vs {:016X} ps {:016X}\n",
      run_draws_, run_vertices_, optional_count(run_tessellated_, "tessellated"),
      optional_count(run_memexport_, "memexport"),
      static_cast<i32>(run_first_.window_offset << 17) >> 17,
      static_cast<i32>(run_first_.window_offset << 1) >> 17, run_first_.scissor_tl & 0x7FFF,
      (run_first_.scissor_tl >> 16) & 0x7FFF, run_first_.scissor_br & 0x7FFF,
      (run_first_.scissor_br >> 16) & 0x7FFF,
      run_scissor_changes_ ? std::format(" (+{} other scissors)", run_scissor_changes_)
                           : std::string(),
      run_first_.bin_select, run_first_.bin_mask, run_first_.vertex_shader_hash,
      run_first_.pixel_shader_hash);
  run_draws_ = 0;
  run_vertices_ = 0;
  run_tessellated_ = 0;
  run_memexport_ = 0;
  run_scissor_changes_ = 0;
}

void FrameDump::AddDraw(const Draw& draw) {
  if (run_first_.window_offset != draw.window_offset || run_first_.bin_select != draw.bin_select ||
      run_first_.bin_mask != draw.bin_mask) {
    FlushRun();
  }
  if (!run_draws_) {
    run_first_ = draw;
  } else if (run_last_.scissor_tl != draw.scissor_tl || run_last_.scissor_br != draw.scissor_br) {
    ++run_scissor_changes_;
  }
  run_last_ = draw;
  ++run_draws_;
  ++totals.draws;
  run_vertices_ += draw.vertices;
  run_tessellated_ += draw.is_tessellated;
  run_memexport_ += draw.is_memexport;
}

void FrameDump::AddEvent(const std::string& line) {
  FlushRun();
  text_ += line;
  text_ += '\n';
}

void FrameDump::AddResolve(const draw_state::ResolveRequest& resolve) {
  ++totals.resolves;
  const bool is_depth = resolve.IsCopyingDepth();
  const draw_state::ResolveEDRAMLayout edram =
      is_depth ? resolve.depth_edram_info : resolve.color_edram_info;
  const xenos::reg::RB_COPY_DEST_INFO dest = resolve.copy_dest_info;
  const draw_state::ResolveCopyDestCoordinates coordinates = resolve.copy_dest_coordinate_info;
  AddEvent(std::format(
      "resolve: source {} {} @ {}t <{}t> {}xMSAA, rectangle {}x{} at +{},{}, samples {}; "
      "destination {:08X} (written {:08X}+{:X}) format {} endian {} swap {} exp bias {} number "
      "{}, texture {}x{}, at {},{}{}{}{}",
      is_depth ? "depth" : "color",
      is_depth ? xenos::GetDepthRenderTargetFormatName(
                     static_cast<xenos::DepthRenderTargetFormat>(edram.format))
               : xenos::GetColorRenderTargetFormatName(
                     static_cast<xenos::ColorRenderTargetFormat>(edram.format)),
      static_cast<u32>(edram.base_tiles), static_cast<u32>(edram.pitch_tiles),
      u32{1} << static_cast<u32>(edram.msaa_samples), resolve.coordinate_info.width_div_8 * 8,
      resolve.height_div_8 * 8, resolve.coordinate_info.edram_offset_x_div_8 * 8,
      resolve.coordinate_info.edram_offset_y_div_8 * 8,
      static_cast<u32>(coordinates.copy_sample_select), resolve.copy_dest_base,
      resolve.copy_dest_extent_start, resolve.copy_dest_extent_length,
      static_cast<u32>(dest.copy_dest_format), static_cast<u32>(dest.copy_dest_endian),
      static_cast<u32>(dest.copy_dest_swap), static_cast<i32>(dest.copy_dest_exp_bias),
      static_cast<u32>(dest.copy_dest_number), coordinates.pitch_aligned_div_32 * 32,
      coordinates.height_aligned_div_32 * 32, coordinates.offset_x_div_8 * 8,
      coordinates.offset_y_div_8 * 8, resolve.copy_dest_extent_length ? "" : ", no copy",
      resolve.IsClearingColor() ? ", clears color" : "",
      resolve.IsClearingDepth() ? ", clears depth" : ""));
}

void FrameDump::AddDirectResolve(size_t texture_count, bool is_memory_written,
                                 bool are_others_outdated) {
  ++totals.direct_resolves;
  AddEvent(std::format("  -> copied directly to {} texture(s), memory copy {}", texture_count,
                       is_memory_written     ? "kept"
                       : are_others_outdated ? "skipped (other textures outdated)"
                                             : "skipped"));
}

void FrameDump::Begin() {
  totals = {};
  text_.clear();
  active_ = true;
}

std::string FrameDump::End(const std::string& time) {
  FlushRun();
  active_ = false;
  ++captures_;
  return std::format(
             "===== frame dump {} at {}: {} draws (+{} second-tile draws merged), {} transfers "
             "(+{} skipped), {} clears forwarded, {} resolves ({} direct to texture), {} texture "
             "loads of GPU-written data, {} failed draws, {} null-texture fetches =====\n",
             captures_, time, totals.draws, totals.tile_draws_merged, totals.transfers,
             totals.transfers_skipped, totals.clears_forwarded, totals.resolves,
             totals.direct_resolves, totals.texture_loads, totals.draw_failures,
             totals.missing_textures) +
         text_ + '\n';
}

void FrameDump::OnSwap(Clock::time_point now, bool enabled) {
  if (active_) {
    const bool is_first = !captures_;
    const std::string frame = End(GetLocalTimeText());
    const std::filesystem::path path = platform::GetExecutableFolder() / "frame_dump.txt";
    std::ofstream file(path, is_first ? std::ios::trunc : std::ios::app);
    if (!(file << frame) && is_first) {
      REXGPU_WARN("gpu.xenos.log_frame_dump: cannot write frame_dump.txt");
    }
  }
  if (!enabled || captures_ >= kMaxCaptures) {
    return;
  }
  if (next_capture_ == Clock::time_point{}) {
    next_capture_ = now + kInterval;
  } else if (now >= next_capture_) {
    next_capture_ = now + kInterval;
    Begin();
  }
}

}  // namespace rex::gpu

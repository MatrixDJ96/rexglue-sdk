/**
 ******************************************************************************
 * Xenia : Xbox 360 Emulator Research Project                                 *
 ******************************************************************************
 * Copyright 2022 Ben Vanik. All rights reserved.                             *
 * Released under the BSD license - see LICENSE in the root for more details. *
 ******************************************************************************
 *
 * @modified    Tom Clay, 2026 - Adapted for ReXGlue runtime
 */

#pragma once

#include <cstdint>
#include <optional>
#include <vector>

#include "gpu/xenos/pipeline/shader/interpreter.h"
#include "gpu/xenos/pipeline/shader/shader.h"
#include "gpu/xenos/xenos_settings.h"
#include <rex/xenos/register.h>
#include <rex/memory.h>
#include <rex/guest.h>

namespace rex::gpu {

class DrawExtentEstimator {
 public:
  DrawExtentEstimator(const xenos::RegisterFile& register_file, const XenosSettings& settings,
                      IPhysicalMemory& memory)
      : register_file_(register_file),
        settings_(settings),
        physical_memory_(memory),
        shader_interpreter_(register_file, memory) {}

  /**
   * Returns the maximum Y in pixels covered by the vertices of the current draw. The bound is
   * exclusive, 0 without indices and 8192 when not estimable.
   *
   * @param vertex_shader Vertex shader with analyzed ucode.
   */
  u32 EstimateVertexMaxY(const Shader& vertex_shader);

  /**
   * Returns the maximum Y in pixels of the EDRAM extent involved in the draw.
   *
   * @param try_to_estimate_vertex_max_y True to allow processing vertices on the CPU.
   * @param vertex_shader Vertex shader with analyzed ucode.
   */
  u32 EstimateMaxY(bool try_to_estimate_vertex_max_y, const Shader& vertex_shader);

  /**
   * Whether the draw is a Direct3D 9 style depth clear (a rectangle replacing
   * all depth and stencil across the render target's width), so the old depth
   * does not have to be transferred into the host render target first.
   *
   * @param vertex_shader Vertex shader with analyzed ucode.
   * @param height The height the transfer is bounded to, from EstimateMaxY.
   */
  bool IsDepthOverwritten(const Shader& vertex_shader, u32 height);

  /**
   * Whether the draw is a single rectangle writing every pixel of a color render target, across the
   * surface width and down to a height, unconditionally (no blending, alpha test, discard, depth or
   * stencil test, all components written).
   *
   * @param vertex_shader Vertex shader with analyzed ucode.
   * @param pixel_shader Pixel shader with analyzed ucode.
   * @param normalized_color_mask Color write mask, 4 bits per render target.
   * @param index The color render target.
   * @param height The height to cover in pixels.
   */
  bool IsColorOverwritten(const Shader& vertex_shader, const Shader& pixel_shader,
                          xenos::reg::RB_DEPTHCONTROL normalized_depth_control,
                          u32 normalized_color_mask, u32 index, u32 height);

 private:
  struct CoveredArea {
    /** The scissor from the origin, in pixels. */
    f32 width;
    f32 height;
    /** The edges in window coordinates, start is for both the left and the top one. */
    f32 start;
    f32 right;
    f32 bottom;
  };
  /**
   * For a draw of a single auto-indexed rectangle (rectangle list with 3
   * vertices) without clipping: runs the vertex shader on the CPU and returns
   * whether the rectangle covers the area with every sample. False if it isn't
   * such a draw, the shader can't be interpreted, or the three vertices aren't
   * three distinct corners of an axis-aligned rectangle.
   */
  bool IsRectangleCovering(const Shader& vertex_shader, const CoveredArea& area);

  class PositionYExportSink : public ShaderInterpreter::ExportSink {
   public:
    void Export(xenos::ucode::ExportRegister export_register, const f32* value,
                u32 value_mask) override;

    void Reset() {
      position_y_.reset();
      position_w_.reset();
      point_size_.reset();
      vertex_kill_.reset();
    }

    const std::optional<f32>& GetPositionY() const { return position_y_; }
    const std::optional<f32>& GetPositionW() const { return position_w_; }
    const std::optional<f32>& GetPointSize() const { return point_size_; }
    const std::optional<u32>& GetVertexKill() const { return vertex_kill_; }

   private:
    std::optional<f32> position_y_;
    std::optional<f32> position_w_;
    std::optional<f32> point_size_;
    std::optional<u32> vertex_kill_;
  };

  class PositionXYExportSink : public ShaderInterpreter::ExportSink {
   public:
    void Export(xenos::ucode::ExportRegister export_register, const f32* value,
                u32 value_mask) override;

    f32 x = 0.0f;
    f32 y = 0.0f;
    bool has_position = false;
    bool killed = false;
  };

  const xenos::RegisterFile& register_file_;
  const XenosSettings& settings_;
  IPhysicalMemory& physical_memory_;

  ShaderInterpreter shader_interpreter_;

  /** One bit per 24-bit vertex index, allocated on first use. */
  std::vector<u64> executed_index_bits_;
  /** Indices with a set bit, to clear after the draw. */
  std::vector<u32> executed_indices_;
};

}  // namespace rex::gpu

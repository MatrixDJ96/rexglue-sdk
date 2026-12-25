/**
 * @file        gpu/xenos/vulkan/color_grade_glsl.h
 * @brief       The compute shader that applies the color grade of the title frame.
 *
 * @copyright   Copyright (c) 2026 Tom Clay <tomc@tctechstuff.com>
 *              All rights reserved.
 *
 * @license     BSD 3-Clause License
 *              See LICENSE file in the project root for full license text.
 */
#pragma once

#include <string>
#include <string_view>

namespace rex::gpu::vulkan {

/** Swap colour grade. The image format is substituted for FORMAT. */
constexpr std::string_view kSwapColorGradeComputeSource = R"(#version 450
layout(local_size_x = 16, local_size_y = 8, local_size_z = 1) in;
layout(push_constant) uniform XeColorGradeConstants {
  uvec2 size;
  float contrast;   // power curve around the pivot (shadows.w)
  float gamma;      // applied after contrast (> 1 darkens mid tones)
  vec4 row_r;       // colour matrix rows: rgb weights, w = offset
  vec4 row_g;
  vec4 row_b;
  vec4 shadows;     // rgb offset weighted towards the shadows, w = contrast pivot
  vec4 highlights;  // rgb offset weighted towards the highlights
  vec4 fade;        // rgb colour, w = amount (lifted / faded blacks)
} xe_grade;
layout(set = 0, binding = 0, FORMAT) uniform image2D xe_grade_dest;
void main() {
  uvec2 pixel = gl_GlobalInvocationID.xy;
  if (any(greaterThanEqual(pixel, xe_grade.size))) {
    return;
  }
  vec4 texel = imageLoad(xe_grade_dest, ivec2(pixel));
  vec3 c = texel.rgb;
  c = vec3(dot(xe_grade.row_r.rgb, c) + xe_grade.row_r.w,
           dot(xe_grade.row_g.rgb, c) + xe_grade.row_g.w,
           dot(xe_grade.row_b.rgb, c) + xe_grade.row_b.w);
  c = clamp(c, 0.0, 1.0);
  // Contrast that keeps black, white and the pivot fixed.
  float p = clamp(xe_grade.shadows.w, 0.05, 0.95);
  vec3 lo = p * pow(max(c / p, vec3(1.0e-6)), vec3(xe_grade.contrast));
  vec3 hi = 1.0 - (1.0 - p) * pow(max((1.0 - c) / (1.0 - p), vec3(1.0e-6)),
                                  vec3(xe_grade.contrast));
  c = mix(hi, lo, lessThan(c, vec3(p)));
  c = pow(max(c, vec3(1.0e-5)), vec3(xe_grade.gamma));
  float luma = dot(c, vec3(0.2126, 0.7152, 0.0722));
  float shadow = (1.0 - luma) * (1.0 - luma);
  c += xe_grade.shadows.rgb * shadow + xe_grade.highlights.rgb * (luma * luma);
  c = mix(c, xe_grade.fade.rgb, xe_grade.fade.w);
  imageStore(xe_grade_dest, ivec2(pixel), vec4(clamp(c, 0.0, 1.0), texel.a));
}
)";

/** Returns the swap colour grade shader for an image of the GLSL format. */
inline std::string GetSwapColorGradeComputeSource(std::string_view format) {
  constexpr std::string_view kFormatPlaceholder = "FORMAT";
  std::string source(kSwapColorGradeComputeSource);
  source.replace(source.find(kFormatPlaceholder), kFormatPlaceholder.size(), format);
  return source;
}

}  // namespace rex::gpu::vulkan

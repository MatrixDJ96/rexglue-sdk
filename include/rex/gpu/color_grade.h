/**
 * @file        gpu/color_grade.h
 *
 * @copyright   Copyright (c) 2026 Tom Clay <tomc@tctechstuff.com>
 *              All rights reserved.
 *
 * @license     BSD 3-Clause License
 *              See LICENSE file in the project root for full license text.
 */

#pragma once

#include <optional>

#include <rex/platform.h>
#include <rex/types.h>

namespace rex::gpu {

/**
 * Swap colour grade: a colour pass the GPU backend runs on the final guest
 * output (after the gamma ramp, before FXAA, presentation and screenshot
 * capture). The game sets it (photo mode filters); the GPU backend reads it
 * once per swap.
 */
struct SwapColorGrade {
  bool enabled = false;
  f32 contrast = 1.0f; /**< power curve around the pivot (shadows[3]) */
  f32 gamma = 1.0f;    /**< > 1 darkens mid tones */
  /** Colour matrix rows: r' = row_r.xyz . rgb + row_r.w (etc.). */
  f32 row_r[4] = {1, 0, 0, 0};
  f32 row_g[4] = {0, 1, 0, 0};
  f32 row_b[4] = {0, 0, 1, 0};
  f32 shadows[4] = {0, 0, 0, 0.4f}; /**< rgb offset weighted to dark tones, [3] = contrast pivot */
  f32 highlights[4] = {0, 0, 0, 0}; /**< rgb offset weighted to bright tones */
  f32 fade[4] = {0, 0, 0, 0};       /**< rgb colour, [3] = amount */
};

/** Copies `grade` (enabled = false turns the pass off). Any thread. */
REX_GPU_API void SetSwapColorGrade(const SwapColorGrade& grade);

/** Returns the grade when one is enabled. Any thread. */
REX_GPU_API std::optional<SwapColorGrade> GetSwapColorGrade();

}  // namespace rex::gpu

/**
 * @file        gpu/xenos/hdr_output.h
 * @brief       Helpers for the HDR output path (hdr_output): color conversions shared by the
 *              host backends.
 *
 * @license     BSD 3-Clause License
 *              See LICENSE file in the project root for full license text.
 */
#pragma once

#include <cmath>

#include <rex/types.h>

namespace rex::gpu {

/**
 * Converts a value in [0, 1] to Xenos 7e3 bits (bits 0:9), rounding to the nearest representable
 * value. For [0, 1] this is the inverse of xenos::Float7e3To32. Values outside [0, 1] are clamped.
 */
inline u32 UnormToFloat7e3(f32 value) {
  if (!(value > 0.0f)) {
    return 0;
  }
  if (value >= 1.0f) {
    return 3u << 7;  // 1.0: exponent 3, mantissa 0.
  }
  if (value < 0.25f) {
    // Denormal: value = mantissa / 512. 0.25 - 1/1024 and up round to 128, which is the bit
    // pattern of the smallest normal value, 0.25.
    return static_cast<u32>(std::lround(value * 512.0f));
  }
  int exponent;
  f32 fraction = std::frexp(value, &exponent);  // value = fraction * 2^exponent, [0.5, 1).
  u32 biased = static_cast<u32>(exponent + 2);
  u32 mantissa = static_cast<u32>(std::lround((fraction * 2.0f - 1.0f) * 128.0f));
  if (mantissa == 128) {
    mantissa = 0;
    ++biased;
  }
  return (biased << 7) | mantissa;
}

/**
 * Re-packs a color clear value packed for a 32bpp k_8_8_8_8 (is_8888) or k_2_10_10_10 render
 * target as k_2_10_10_10_FLOAT, for clearing a render target that the HDR output path stores as
 * 7e3 on the host.
 */
inline u32 RepackColorClearAsFloat7e3(u32 packed, bool is_8888) {
  u32 result = 0;
  for (u32 i = 0; i < 3; ++i) {
    f32 value = is_8888 ? static_cast<f32>((packed >> (8 * i)) & 0xFF) * (1.0f / 255.0f)
                        : static_cast<f32>((packed >> (10 * i)) & 0x3FF) * (1.0f / 1023.0f);
    result |= UnormToFloat7e3(value) << (10 * i);
  }
  u32 alpha = is_8888
                  ? static_cast<u32>(std::lround(static_cast<f32>(packed >> 24) * (3.0f / 255.0f)))
                  : packed >> 30;
  return result | (alpha << 30);
}

}  // namespace rex::gpu

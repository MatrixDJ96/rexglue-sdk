/**
 * @file        gpu/frame_image.h
 *
 * @copyright   Copyright (c) 2026 Tom Clay <tomc@tctechstuff.com>
 *              All rights reserved.
 *
 * @license     BSD 3-Clause License
 *              See LICENSE file in the project root for full license text.
 */

#pragma once

#include <vector>

#include <rex/types.h>

namespace rex::gpu {

/** A finished title frame, copied to host memory. */
struct FrameImage {
  u32 width = 0;
  u32 height = 0;
  /** Rows from top to bottom without padding, 4 bytes a pixel in the order R, G, B and 255. */
  std::vector<u8> pixels;
};

}  // namespace rex::gpu

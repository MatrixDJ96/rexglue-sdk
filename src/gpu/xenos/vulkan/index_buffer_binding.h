/**
 * @file        gpu/xenos/vulkan/index_buffer_binding.h
 * @brief       Keeps guest memory bound as the index buffer across draws
 *              (gpu.vulkan.reuse_index_buffer_binding)
 *
 * @license     BSD 3-Clause License
 *              See LICENSE file in the project root for full license text.
 *
 * Adapted from NSA88's Fable II Vulkan work (himdo/Fable-2-Recomp#301).
 */

#pragma once

#include <rex/types.h>

namespace rex::gpu::vulkan {

/**
 * The index buffer bound at offset 0 in a command buffer, null when it is unknown or bound at
 * another offset. A new command buffer has no binding, so reset it there.
 */
template <typename Buffer>
struct SharedIndexBufferBinding {
  Buffer buffer = {};
  u32 index_size = 0;
};

struct IndexBufferBindPlan {
  /** Whether to bind the buffer, at offset, before the draw. */
  bool bind;
  u64 offset;
  /** The firstIndex of the draw. */
  u32 first_index;
};

/**
 * Plans the index buffer bind of a draw. A draw that can't share the binding at offset 0 binds at
 * its own offset, which ends the shared binding.
 *
 * @param binding The binding of the command buffer, updated to the one after the draw.
 * @param share Whether the draw may use the buffer bound at offset 0.
 * @param index_size 2 or 4 bytes.
 * @param offset The offset of the indices in the buffer, in bytes.
 * @param buffer_size The size of a buffer that may be shared, in bytes.
 */
template <typename Buffer>
IndexBufferBindPlan PlanIndexBufferBind(SharedIndexBufferBinding<Buffer>& binding, bool share,
                                        Buffer buffer, u32 index_size, u64 offset, u32 index_count,
                                        u32 buffer_size) {
  if (!share || offset % index_size || offset > buffer_size ||
      u64{index_count} * index_size > buffer_size - offset) {
    binding = {};
    return {true, offset, 0};
  }
  const bool bound = binding.buffer == buffer && binding.index_size == index_size;
  binding = {buffer, index_size};
  return {!bound, 0, static_cast<u32>(offset / index_size)};
}

}  // namespace rex::gpu::vulkan

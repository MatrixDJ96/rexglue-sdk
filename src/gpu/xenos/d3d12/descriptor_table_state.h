/**
 * @file        gpu/xenos/d3d12/descriptor_table_state.h
 * @brief       Which guest root parameters stay valid when a descriptor heap changes
 *
 * @license     BSD 3-Clause License
 *              See LICENSE file in the project root for full license text.
 */

#pragma once

#include <rex/types.h>

namespace rex::gpu::d3d12 {

/**
 * SetDescriptorHeaps leaves every descriptor table undefined when either heap changes, even the
 * tables in the heap that stays bound. The guest root signatures have all their root CBVs, which
 * stay valid, before the first table.
 *
 * @tparam FirstTable The index of the first descriptor table in the root signature.
 * @param up_to_date The root parameters that are up to date, a bit for each.
 */
template <u32 FirstTable>
constexpr u32 AfterHeapChange(u32 up_to_date) {
  static_assert(FirstTable < 32);
  return up_to_date & ((u32{1} << FirstTable) - 1);
}

}  // namespace rex::gpu::d3d12

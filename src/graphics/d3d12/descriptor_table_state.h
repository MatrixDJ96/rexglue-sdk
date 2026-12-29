#pragma once

#include <cstdint>

namespace rex::graphics::d3d12 {

// SetDescriptorHeaps invalidates every table when either heap changes, even
// the tables in the heap that stayed bound. Both guest signatures put all
// root CBVs before the first descriptor table. Preserve only those CBVs.
template <uint32_t FirstTable>
constexpr uint32_t AfterHeapChange(uint32_t valid) {
  static_assert(FirstTable < 32);
  return valid & ((uint32_t{1} << FirstTable) - 1);
}

}  // namespace rex::graphics::d3d12

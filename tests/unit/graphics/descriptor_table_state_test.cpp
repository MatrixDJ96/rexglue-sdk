#include <catch2/catch_test_macros.hpp>
#include "graphics/d3d12/descriptor_table_state.h"

namespace {
template <unsigned Base, unsigned Count>
void CheckHeapChange() {
  using rex::graphics::d3d12::AfterHeapChange;
  for (uint32_t previous = 0; previous < (1u << Count); ++previous) {
    const auto next = AfterHeapChange<Base>(previous);
    // Compare against a per-slot command list with fresh tables.
    for (unsigned i = 0; i < Count; ++i) {
      const auto bit = 1u << i;
      REQUIRE((next & bit) == (i < Base ? previous & bit : 0u));
    }
    REQUIRE(AfterHeapChange<Base>(next) == next);
  }
}
}  // namespace

TEST_CASE("D3D12 heap switches invalidate tables from both heaps", "[graphics][d3d12]") {
  CheckHeapChange<5, 10>();  // Bindful: shared memory and up to four shader tables.
  CheckHeapChange<7, 10>();  // Bindless: shared memory, sampler and view tables.
}

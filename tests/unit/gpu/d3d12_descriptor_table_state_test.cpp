/**
 * @file        tests/unit/gpu/d3d12_descriptor_table_state_test.cpp
 * @brief       Unit tests for the root parameters kept when a descriptor heap changes
 *              (gpu/xenos/d3d12/descriptor_table_state.h)
 *
 * @license     BSD 3-Clause License
 *              See LICENSE file in the project root for full license text.
 */

#include "rex_test.h"

#include <rex/types.h>

#include "gpu/xenos/d3d12/descriptor_table_state.h"

using rex::u32;
using rex::gpu::d3d12::AfterHeapChange;

namespace {

template <u32 FirstTable, u32 Count>
void CheckHeapChange() {
  for (u32 previous = 0; previous < (u32{1} << Count); ++previous) {
    const u32 next = AfterHeapChange<FirstTable>(previous);
    for (u32 i = 0; i < Count; ++i) {
      const u32 bit = u32{1} << i;
      REQUIRE((next & bit) == (i < FirstTable ? previous & bit : 0u));
    }
  }
}

}  // namespace

REX_TEST_CASE("AfterHeapChange keeps the root CBVs and no table", "[gpu][d3d12][descriptor_heap]") {
  SECTION("bindful: shared memory and up to four shader tables") {
    CheckHeapChange<5, 10>();
  }

  SECTION("bindless: shared memory, sampler and view tables") {
    CheckHeapChange<7, 10>();
  }
}

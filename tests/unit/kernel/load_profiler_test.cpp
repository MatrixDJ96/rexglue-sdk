/**
 * @file        tests/unit/kernel/load_profiler_test.cpp
 *
 * @license     BSD 3-Clause License
 *              See LICENSE file in the project root for full license text.
 */

#include "rex_test.h"

#include <array>
#include <bit>

#include "kernel/load_profiler.h"

using rex::u64;
using rex::kernel::DescribeWait;
using rex::kernel::FindGuestFunction;
using rex::kernel::WaitKind;

REX_TEST_CASE("A wait is described by its call, its object and its size",
              "[kernel][load_profiler]") {
  CHECK(DescribeWait(WaitKind::kKeSingle, 0x82010000, "mutant", 1) ==
        "KeWaitForSingleObject mutant 0x82010000");
  CHECK(DescribeWait(WaitKind::kNtMultiple, 0xF8000010, "event", 3) ==
        "NtWaitForMultipleObjectsEx event 0xf8000010 (+2 more objects)");
  CHECK(DescribeWait(WaitKind::kSignalAndWait, 0xF8000010, "semaphore", 1) ==
        "NtSignalAndWaitForSingleObjectEx semaphore 0xf8000010");
  CHECK(DescribeWait(WaitKind::kSleep, 16'500, "sleep", 1) ==
        "KeDelayExecutionThread sleep (asked 16 ms)");
}

REX_TEST_CASE("A host address belongs to the last function that starts before it",
              "[kernel][load_profiler]") {
  const std::array functions{
      PPCFuncMapping{0x82020000, std::bit_cast<PPCFunc*>(u64{0x1000})},
      PPCFuncMapping{0x82010000, std::bit_cast<PPCFunc*>(u64{0x2000})},
  };
  CHECK(FindGuestFunction(functions, 0xFFF) == 0);
  CHECK(FindGuestFunction(functions, 0x1000) == 0x82020000);
  CHECK(FindGuestFunction(functions, 0x1FFF) == 0x82020000);
  CHECK(FindGuestFunction(functions, 0x2000) == 0x82010000);
  CHECK(FindGuestFunction(functions, 0x9000) == 0x82010000);
  CHECK(FindGuestFunction({}, 0x1000) == 0);
}

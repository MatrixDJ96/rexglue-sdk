/**
 * @file        tests/unit/gpu/readback_addresses_test.cpp
 * @brief       The address list of gpu.xenos.readback_resolve_force_addresses.
 *
 * @copyright   Copyright (c) 2026 Tom Clay <tomc@tctechstuff.com>
 *              All rights reserved.
 *
 * @license     BSD 3-Clause License
 *              See LICENSE file in the project root for full license text.
 */

#include "rex_test.h"

#include "gpu/xenos/readback_addresses.h"

using rex::gpu::IsReadbackAddressListed;

REX_TEST_CASE("A forced readback address covers its window only", "[gpu]") {
  CHECK(IsReadbackAddressListed("0x12704000", 0x12704000));
  CHECK(IsReadbackAddressListed("0x12704000", 0x12713FFF));
  CHECK_FALSE(IsReadbackAddressListed("0x12704000", 0x12714000));
  CHECK_FALSE(IsReadbackAddressListed("0x12704000", 0x12703FFF));
}

REX_TEST_CASE("A forced readback address list takes several addresses and skips malformed ones",
              "[gpu]") {
  constexpr const char* kList = " 0x12704000 ,junk,, 0x1G,15000000";
  CHECK(IsReadbackAddressListed(kList, 0x12704000));
  CHECK(IsReadbackAddressListed(kList, 0x15000000));
  CHECK_FALSE(IsReadbackAddressListed(kList, 0));
  CHECK_FALSE(IsReadbackAddressListed(kList, 1));
  CHECK_FALSE(IsReadbackAddressListed("", 0));
}

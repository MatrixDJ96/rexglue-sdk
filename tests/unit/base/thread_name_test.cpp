/**
 * @file        tests/unit/base/thread_name_test.cpp
 *
 * @copyright   Copyright (c) 2026 Tom Clay <tomc@tctechstuff.com>
 *              All rights reserved.
 *
 * @license     BSD 3-Clause License
 *              See LICENSE file in the project root for full license text.
 */

#include "rex_test.h"

#include <rex/platform.h>

#if REX_PLATFORM_LINUX && !REX_PLATFORM_ANDROID

#include <array>
#include <string>

#include <pthread.h>

#include <rex/platform/thread.h>

REX_TEST_CASE("A thread name past the Linux limit is cut and not refused", "[base][thread_name]") {
  std::string name;
  rex::platform::Spawn("GameThread (F8000034)", [&name](const std::stop_token&) {
    std::array<char, 16> buffer{};
    pthread_getname_np(pthread_self(), buffer.data(), buffer.size());
    name = buffer.data();
  }).join();
  CHECK(name == "GameThread (F80");
}

#endif

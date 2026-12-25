/**
 * @file        gpu/xenos/readback_addresses.h
 * @brief       The address list of gpu.xenos.readback_resolve_force_addresses.
 *
 * @copyright   Copyright (c) 2026 Tom Clay <tomc@tctechstuff.com>
 *              All rights reserved.
 *
 * @license     BSD 3-Clause License
 *              See LICENSE file in the project root for full license text.
 */
#pragma once

#include <algorithm>
#include <charconv>
#include <string_view>

#include <rex/types.h>

namespace rex::gpu {

/**
 * Each entry matches [addr, addr + kForceReadbackWindow). The window must be
 * small: 0x12704000 sits in a densely-packed region with other EDRAM resolve
 * targets (e.g. 0x12724000) blitted in rapid bursts. A wide window forces an
 * immediate GPU-sync readback for each, stalling the GPU mid-frame (the dog
 * looked glitchy / red / shifting). 64 KiB covers the target while the nearest
 * unrelated target is 128 KiB away.
 */
inline constexpr u32 kForceReadbackWindow = 1u << 16;

/**
 * True when an address is in the window of one of the entries of a list.
 *
 * @param list Guest base addresses in hex separated by commas, with or without 0x. A malformed
 *             entry is ignored.
 */
inline bool IsReadbackAddressListed(std::string_view list, u32 address) {
  while (!list.empty()) {
    const size_t comma = list.find(',');
    std::string_view item = list.substr(0, comma);
    list.remove_prefix(comma == std::string_view::npos ? list.size() : comma + 1);
    // Trim surrounding whitespace.
    item.remove_prefix(std::min(item.find_first_not_of(" \t"), item.size()));
    item.remove_suffix(item.size() - (item.find_last_not_of(" \t") + 1));
    if (item.starts_with("0x") || item.starts_with("0X")) {
      item.remove_prefix(2);
    }
    u32 base = 0;
    const char* const end = item.data() + item.size();
    const auto [parsed_end, error] = std::from_chars(item.data(), end, base, 16);
    if (error == std::errc{} && parsed_end == end && address >= base &&
        address - base < kForceReadbackWindow) {
      return true;
    }
  }
  return false;
}

}  // namespace rex::gpu

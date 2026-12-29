/**
 * @file        kernel/runtime_settings.h
 *
 * @copyright   Copyright (c) 2026 Tom Clay <tomc@tctechstuff.com>
 *              All rights reserved.
 *
 * @license     BSD 3-Clause License
 *              See LICENSE file in the project root for full license text.
 */

#pragma once

#include <string>

#include <rex/platform.h>
#include <rex/setting.h>
#include <rex/types.h>

namespace rex::kernel {

class REX_KERNEL_API RuntimeSettings final : public SettingOwner {
 public:
  REX_SETTING(u32, heap_size_mb, 256, "First shim heap segment in MiB", Range{4, 2048},
              kLockedInGame);
  REX_SETTING(u32, title_memory_mb, 480, "Title memory cap in MiB. When 0, there is no cap",
              Range{0, 512}, kLockedInGame);
  REX_SETTING(bool, writable_code_segments, false, "Load code and read only data writable",
              kLockedInGame);
  REX_SETTING(bool, protect_zero, true, "The first 64 KiB fault on any access", kLockedInGame);
  REX_SETTING(bool, protect_on_release, false, "Released memory faults on access", kLockedInGame);
  REX_SETTING(bool, scribble_heap, false, "Fill new heap memory with a pattern", kLockedInGame);
  REX_SETTING(bool, ignore_thread_priorities, true, "Ignore guest thread priorities");
  REX_SETTING(bool, ignore_thread_affinities, true, "Ignore guest thread affinities");
  REX_SETTING(bool, ffmpeg_verbose, false, "Log FFmpeg messages for XMA decoding");
  REX_SETTING(u32, terminate_timeout_ms, 2000, "Time Unload waits for guest threads to exit",
              Range{0, 60000});

  REX_SETTING(bool, faster_loading, false,
              "EXPERIMENTAL, off by default. Shortens game loads by running the guest clock "
              "faster for short moments (idle_boost while the game thread mostly sleeps, "
              "stall_boost while no frames are presented), so the game's timed waits end sooner. "
              "Side effects: game time jumps forward a few seconds in total during a load, so "
              "anything timed in game time can briefly run fast, and a small background thread "
              "plus per-read/per-sleep bookkeeping runs. Logs [idle-boost] and [stall-boost] "
              "lines");
  REX_SETTING(f64, idle_boost, 16.0,
              "faster_loading: early in a load, while the GameThread mostly sleeps and almost "
              "nothing is read from disk, run the guest clock this many times faster so the "
              "game's timed waits end sooner. 1 or less = off, max 16",
              Range{0.0, 16.0});
  REX_SETTING(f64, stall_boost, 8.0,
              "faster_loading: while no frame is presented for 250 ms during a load, run the "
              "guest clock this many times faster, so a guest-time timeout in the game (about 5 "
              "s near the end of the Continue load) ends sooner. 1 or less = off, max 16",
              Range{0.0, 16.0});
  REX_SETTING(u32, idle_boost_window_s, 30,
              "idle_boost: only within this many seconds after a load starts", Range{1, 3600});
  REX_SETTING(u32, stall_boost_max_s, 15,
              "faster_loading: give up and return to normal speed after a boost has run this many "
              "seconds",
              Range{1, 3600});
  REX_SETTING(std::string, idle_boost_thread, "GameThread",
              "Name of the guest thread whose sleep starts idle_boost", kLockedInGame);

  RuntimeSettings();
};

}  // namespace rex::kernel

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
  REX_SETTING(
      f64, stall_boost, 8.0,
      "faster_loading: while no frame is presented for diag_stall_ms during a load, run "
      "the guest clock this many times faster, so a guest-time timeout in the game (about 5 "
      "s near the end of the Continue load) ends sooner. 1 or less = off, max 16",
      Range{0.0, 16.0});
  REX_SETTING(u32, idle_boost_window_s, 30,
              "idle_boost: only within this many seconds after a load starts", Range{1, 3600});
  REX_SETTING(u32, stall_boost_max_s, 15,
              "faster_loading: give up and return to normal speed after a boost has run this many "
              "seconds",
              Range{1, 3600});
  REX_SETTING(bool, load_timer, false,
              "Diagnostic: time loads and log [load-timer] lines (also runs while faster_loading "
              "is on). A load is a stretch of heavy disk reading (load_timer_start_mb in one "
              "second) that ends after load_timer_quiet_s seconds without reads");
  REX_SETTING(u32, load_timer_start_mb, 20,
              "MB read within one second that start a load (load_timer, faster_loading)",
              Range{1, 4096});
  REX_SETTING(u32, load_timer_quiet_s, 5,
              "Seconds without reads that end a load (load_timer, faster_loading)", Range{1, 3600});
  REX_SETTING(bool, diag_load_profile, false,
              "Diagnostic: once a second, log guest disk reads and, per thread, CPU use, sleeps, "
              "waits and yields ([load-prof] lines), long waits ([wait]) and stalls ([stall]). For "
              "finding what loading time is spent on. Costs CPU");
  REX_SETTING(bool, diag_load_profile_sample, false,
              "Diagnostic: with diag_load_profile, sample where the busiest guest threads spend "
              "their time and log the hottest functions and call chains once a second "
              "([load-prof-hot] and [load-prof-chain] lines). Uses the .pdb next to the exe for "
              "names when there is one. Windows only");
  REX_SETTING(u32, diag_wait_min_ms, 100,
              "diag_load_profile: guest waits and sleeps at least this long are logged as [wait] "
              "lines with the game functions that made them",
              Range{1, 60000});
  REX_SETTING(u32, diag_stall_ms, 250,
              "A gap of this many ms between presented frames is a stall: it starts stall_boost "
              "(faster_loading) and, with diag_load_profile, is logged as a [stall] with what "
              "every game thread is doing during it",
              Range{1, 60000});
  REX_SETTING(std::string, idle_boost_thread, "GameThread",
              "Name of the guest thread whose sleep starts idle_boost", kLockedInGame);

  REX_SETTING(bool, audio_worker_high_priority, false,
              "Run the audio worker thread at above-normal priority (Windows only). "
              "Can reduce dropouts when the CPU is busy",
              kRequiresRestart);
  // A kick decodes its contexts inline (see WriteRegister), and a kick is the
  // only thing that enables a context, so the sweep this wakes normally finds
  // nothing left to do. It still costs a thread wake and a pass over all 320
  // contexts per kick, and a title can kick several times per audio frame.
  REX_SETTING(bool, xma_kick_wakes_worker, true,
              "Wake the XMA worker to sweep every context after each kick, though the "
              "kick has already decoded its own contexts inline. Off saves a thread wake "
              "per kick");
  // The yield is inherited from Xenia and lets a title that polls
  // XAudioGetVoiceCategoryVolumeChangeMask in a loop give the CPU away. Fable II
  // instead calls it at most once per mix pass, in
  // AudioRender_UpdateAndRun_82CDABC8 just before it releases the semaphore that
  // wakes its mixing workers. A 1 us sleep is a short nanosleep on Linux, so on a
  // busy machine the render thread can hand away the rest of its timeslice at the
  // worst moment, once per 5.3 ms frame. On Windows it is a busy wait of 1 us.
  REX_SETTING(bool, audio_volume_mask_yield, true,
              "Sleep 1 us in XAudioGetVoiceCategoryVolumeChangeMask, which yields the CPU on "
              "Linux. Off can reduce audio dropouts there in titles that call it once per mix, "
              "not in a polling loop");

  RuntimeSettings();
};

}  // namespace rex::kernel

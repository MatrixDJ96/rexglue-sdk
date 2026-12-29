/**
 * @file        audio/downmix.cpp
 * @brief       Output-stage mix parameters: 5.1 fold, 5.1 matrix and master gain
 *
 * @copyright   Copyright (c) 2026 Tom Clay <tomc@tctechstuff.com>
 *              All rights reserved.
 *
 * @license     BSD 3-Clause License
 *              See LICENSE file in the project root for full license text.
 */
#include <atomic>
#include <mutex>

#include <rex/audio/downmix.h>

namespace rex::audio {
namespace {

// Writers serialize control changes. The device never waits on the mutex
// and samples the publication version once on the unchanged path. Each
// coefficient is atomic so an interrupted read cannot race a publication.
static_assert(std::atomic<float>::is_always_lock_free);
static_assert(std::atomic<uint32_t>::is_always_lock_free);
std::mutex g_mutex;
OutputMix current;
std::atomic<uint32_t> sequence{2};
std::atomic<float> values[8]{
    current.stereo.center,   current.stereo.surround,   current.stereo.lfe,   current.stereo.scale,
    current.surround.center, current.surround.surround, current.surround.lfe, current.gain};

void PublishLocked() {
  sequence.fetch_add(1);
  const auto& s = current.stereo;
  const auto& m = current.surround;
  const float next[]{s.center, s.surround, s.lfe, s.scale,
                     m.center, m.surround, m.lfe, current.gain};
  for (unsigned i = 0; i < 8; ++i)
    values[i].store(next[i]);
  sequence.fetch_add(1);
}
}  // namespace

bool TryReadOutputMix(OutputMix& snapshot, uint32_t& version) {
  const uint32_t begin = sequence.load();
  if (begin & 1u)
    return false;
  if (begin == version)
    return true;
  OutputMix next;
  {
    next.stereo = {values[0].load(), values[1].load(), values[2].load(), values[3].load()};
    next.surround = {values[4].load(), values[5].load(), values[6].load()};
    next.gain = values[7].load();
  }
  if (sequence.load() != begin)
    return false;
  snapshot = next;
  version = begin;
  return true;
}

void SetOutputMix(const OutputMix& mix) {
  std::lock_guard lock(g_mutex);
  current = mix;
  PublishLocked();
}

void SetStereoFold(const StereoFold& fold) {
  std::lock_guard lock(g_mutex);
  current.stereo = fold;
  PublishLocked();
}

StereoFold GetStereoFold() {
  std::lock_guard lock(g_mutex);
  return current.stereo;
}

void SetSurroundMix(const SurroundMix& mix) {
  std::lock_guard lock(g_mutex);
  current.surround = mix;
  PublishLocked();
}

SurroundMix GetSurroundMix() {
  std::lock_guard lock(g_mutex);
  return current.surround;
}

void SetOutputGain(float linear) {
  std::lock_guard lock(g_mutex);
  current.gain = linear;
  PublishLocked();
}

float GetOutputGain() {
  std::lock_guard lock(g_mutex);
  return current.gain;
}

}  // namespace rex::audio

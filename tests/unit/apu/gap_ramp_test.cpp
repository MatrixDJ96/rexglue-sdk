/**
 * @file        tests/unit/apu/gap_ramp_test.cpp
 * @brief       Unit tests for the gap ramp of the mix (apu/gap_ramp.h)
 *
 * @license     BSD 3-Clause License
 *              See LICENSE file in the project root for full license text.
 */

#include "rex_test.h"

#include <algorithm>
#include <array>
#include <vector>

#include <rex/apu/audio_driver.h>
#include <rex/types.h>

#include "apu/gap_ramp.h"

using rex::f32;
using rex::u32;
using rex::apu::GapRamp;

namespace {

constexpr u32 kChannelSamples = rex::apu::kAudioChannelSamples;

}  // namespace

REX_TEST_CASE("GapRamp leaves uninterrupted audio unchanged", "[apu][gap_ramp]") {
  GapRamp ramp;
  constexpr u32 kChannels = 2;
  std::vector<f32> data(kChannelSamples * kChannels);
  for (int pass = 0; pass < 3; ++pass) {
    for (size_t i = 0; i < data.size(); ++i) {
      data[i] = 0.5f + 0.001f * static_cast<f32>(i % 97) - 0.1f * pass;
    }
    const auto before = data;
    ramp.Output(data.data(), kChannelSamples, kChannels, false);
    CHECK(data == before);
  }
  CHECK(ramp.playing());
}

REX_TEST_CASE("GapRamp fades out to silence over 1 ms when frames stop", "[apu][gap_ramp]") {
  GapRamp ramp;
  constexpr u32 kChannels = 2;
  std::vector<f32> data(kChannelSamples * kChannels, 0.8f);
  ramp.Output(data.data(), kChannelSamples, kChannels, false);

  std::vector<f32> gap(100 * kChannels, -1.0f);
  CHECK(ramp.Missing(gap.data(), 100, kChannels, false));
  CHECK_FALSE(ramp.playing());
  // Falling, never above the last real sample, and silent once the fade ends.
  CHECK(gap[0] < 0.8f);
  CHECK(gap[0] > 0.7f);
  for (u32 i = 1; i < GapRamp::kFadeSamples; ++i) {
    CHECK(gap[i * kChannels] <= gap[(i - 1) * kChannels]);
  }
  for (u32 i = GapRamp::kFadeSamples - 1; i < 100; ++i) {
    CHECK(gap[i * kChannels] == 0.0f);
    CHECK(gap[i * kChannels + 1] == 0.0f);
  }

  // Only the first gap call after audio counts as the start of an underrun.
  CHECK_FALSE(ramp.Missing(gap.data(), 100, kChannels, false));
}

REX_TEST_CASE("GapRamp carries the fade across short gap callbacks", "[apu][gap_ramp]") {
  GapRamp ramp;
  constexpr u32 kChannels = 1;
  std::vector<f32> data(kChannelSamples, 1.0f);
  ramp.Output(data.data(), kChannelSamples, kChannels, false);

  std::vector<f32> fade;
  for (int call = 0; call < 6; ++call) {
    std::array<f32, 10> part{};
    ramp.Missing(part.data(), 10, kChannels, false);
    fade.insert(fade.end(), part.begin(), part.end());
  }
  for (size_t i = 1; i < fade.size(); ++i) {
    CHECK(fade[i] <= fade[i - 1]);
  }
  CHECK(fade[GapRamp::kFadeSamples - 2] > 0.0f);
  CHECK(fade[GapRamp::kFadeSamples - 1] == 0.0f);
}

REX_TEST_CASE("GapRamp fades the next frame in from the last output after a gap",
              "[apu][gap_ramp]") {
  GapRamp ramp;
  constexpr u32 kChannels = 1;
  std::vector<f32> data(kChannelSamples, 1.0f);
  ramp.Output(data.data(), kChannelSamples, kChannels, false);
  std::vector<f32> gap(kChannelSamples);
  ramp.Missing(gap.data(), kChannelSamples, kChannels, false);

  std::fill(data.begin(), data.end(), 1.0f);
  ramp.Output(data.data(), kChannelSamples, kChannels, false);
  CHECK(data[0] > 0.0f);
  CHECK(data[0] < 0.1f);
  for (u32 i = 1; i < GapRamp::kFadeSamples; ++i) {
    CHECK(data[i] >= data[i - 1]);
  }
  // From the end of the fade on, the frame is untouched.
  for (u32 i = GapRamp::kFadeSamples - 1; i < kChannelSamples; ++i) {
    CHECK(data[i] == 1.0f);
  }
  CHECK(ramp.playing());
}

REX_TEST_CASE("GapRamp writes silence for a muted frame or gap", "[apu][gap_ramp]") {
  GapRamp ramp;
  constexpr u32 kChannels = 6;
  std::vector<f32> data(kChannelSamples * kChannels, 0.9f);
  ramp.Output(data.data(), kChannelSamples, kChannels, true);
  for (f32 sample : data) {
    CHECK(sample == 0.0f);
  }

  std::fill(data.begin(), data.end(), 0.9f);
  ramp.Output(data.data(), kChannelSamples, kChannels, false);
  std::vector<f32> gap(64 * kChannels, -1.0f);
  ramp.Missing(gap.data(), 64, kChannels, true);
  for (f32 sample : gap) {
    CHECK(sample == 0.0f);
  }
}

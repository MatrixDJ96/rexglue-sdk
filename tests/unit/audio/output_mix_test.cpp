// Released under the BSD 3-Clause License. See LICENSE in the SDK root.
#include <array>
#include <atomic>
#include <bit>
#include <cstdint>
#include <thread>

#include <catch2/catch_test_macros.hpp>
#include <rex/audio/conversion.h>
#include <rex/audio/downmix.h>

namespace rex::audio {

TEST_CASE("Device sees complete mixes across simultaneous control updates", "[audio]") {
  const OutputMix old{GetStereoFold(), GetSurroundMix(), GetOutputGain()};
  const auto make = [](float v) { return OutputMix{{v, v, v, v}, {v, v, v}, v}; };
  SetOutputMix(make(1));
  OutputMix snapshot;
  uint32_t version = 0;
  CHECK(TryReadOutputMix(snapshot, version));
  std::atomic<bool> ready{false};
  std::thread writer([&] {
    while (!ready.load())
      std::this_thread::yield();
    for (unsigned i = 0; i < 20000; ++i)
      SetOutputMix(make(i & 1 ? 0.25f : 0.75f));
  });
  ready = true;
  bool coherent = true;
  for (unsigned i = 0; i < 40000; ++i) {
    TryReadOutputMix(snapshot, version);
    const auto& s = snapshot.stereo;
    const auto& m = snapshot.surround;
    const auto v = snapshot.gain;
    coherent &= s.center == v && s.surround == v && s.lfe == v && s.scale == v && m.center == v &&
                m.surround == v && m.lfe == v;
  }
  writer.join();
  CHECK(coherent);
  CHECK(TryReadOutputMix(snapshot, version));
  CHECK(snapshot.gain == 0.25f);
  SetOutputGain(0.5f);
  CHECK(TryReadOutputMix(snapshot, version));
  CHECK(snapshot.gain == 0.5f);
  CHECK(snapshot.stereo.center == 0.25f);
  SetOutputMix(old);
}

TEST_CASE("Center, rear and front impulses reach the intended device channels", "[audio]") {
  alignas(32) std::array<float, 256 * 6> input{}, surround{}, stereo{};
  for (unsigned c = 0; c < 6; ++c) {
    input.fill(0);
    input[256 * c + 27] = std::bit_cast<float>(std::byteswap(std::bit_cast<uint32_t>(0.5f)));
    conversion::sequential_6_BE_to_interleaved_2_LE(stereo.data(), input.data(), 256, {}, 1);
    conversion::sequential_6_BE_to_interleaved_6_LE(surround.data(), input.data(), 256, {}, 1);
    for (unsigned i = 0; i < 6; ++i)
      CHECK(surround[6 * 27 + i] == (c == i ? 0.5f : 0.0f));
    CHECK((stereo[54] > 0) == (c == 0 || c == 2 || c == 4));
    CHECK((stereo[55] > 0) == (c == 1 || c == 2 || c == 5));
  }
}

}  // namespace rex::audio

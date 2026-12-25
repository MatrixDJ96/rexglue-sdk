/**
 * @file        tests/unit/gpu/shader_constant_overrides_test.cpp
 * @brief       Unit tests for per-shader float constant overrides
 *              (gpu/xenos/shader_constant_overrides.h)
 *
 * @license     BSD 3-Clause License
 *              See LICENSE file in the project root for full license text.
 */

#include "rex_test.h"

#include <string>
#include <vector>

#include <rex/types.h>

#include "gpu/xenos/shader_constant_overrides.h"

using rex::f32;
using rex::u32;
using rex::u64;
using rex::gpu::ShaderConstantOverrides;

namespace {

constexpr u64 kShader = 0x0F99810F072BF0FC;

void Set(u64 map[4], u32 constant) {
  map[constant >> 6] |= u64{1} << (constant & 63);
}

}  // namespace

REX_TEST_CASE("A shader hash is read with and without 0x", "[gpu][constant_overrides]") {
  CHECK(rex::gpu::ParseShaderHash("0F99810F072BF0FC") == kShader);
  CHECK(rex::gpu::ParseShaderHash("0x0F99810F072BF0FC") == kShader);
  CHECK_FALSE(rex::gpu::ParseShaderHash(""));
  CHECK_FALSE(rex::gpu::ParseShaderHash("0x"));
  CHECK_FALSE(rex::gpu::ParseShaderHash("0F99810F072BF0FC:c1.x*2"));
}

REX_TEST_CASE("ShaderConstantOverrides parsing", "[gpu][constant_overrides]") {
  SECTION("an empty spec has no entries") {
    const ShaderConstantOverrides overrides("");
    CHECK(overrides.IsEmpty());
    CHECK(overrides.GetMalformedCount() == 0);
  }

  SECTION("a valid entry is found by its ucode hash, whitespace ignored") {
    const ShaderConstantOverrides overrides(
        " 0F99810F072BF0FC : c47.z*rsx, c47.w*rsy, c77.x*0.75 ");
    CHECK(overrides.GetMalformedCount() == 0);
    const auto* entry = overrides.Find(kShader);
    REQUIRE(entry != nullptr);
    CHECK(entry->ops.size() == 3);
    CHECK(overrides.Find(0x1234) == nullptr);
  }

  SECTION("malformed entries are skipped and counted, valid ones kept") {
    const ShaderConstantOverrides overrides(
        "12:c3.xw=1;junk;13:c300.x*2;14:c1.q*2;15:c1.x*;16:;:c1.x*2;17:c1.x*2,;18:c1.x/2");
    CHECK(overrides.GetMalformedCount() == 8);
    CHECK(overrides.Find(0x12) != nullptr);
    CHECK(overrides.Find(0x13) == nullptr);
    CHECK(overrides.Find(0x17) == nullptr);
  }

  SECTION("other malformed entries") {
    for (const char* text : {"19:c1*2", "1A:c1.*2", "1B:c1.x*2z", "XY:c1.x*2", "1C:c"}) {
      INFO(text);
      const ShaderConstantOverrides overrides(std::string(text) + ";99:c1.x*2");
      CHECK(overrides.GetMalformedCount() == 1);
      CHECK(overrides.Find(0x99) != nullptr);
    }
  }

  SECTION("several entries are separated by semicolons") {
    const ShaderConstantOverrides overrides("1:c0.x*2;2:c1.y=3");
    CHECK(overrides.Find(1) != nullptr);
    CHECK(overrides.Find(2) != nullptr);
  }
}

REX_TEST_CASE("ShaderConstantOverrides::ApplyToConstant", "[gpu][constant_overrides]") {
  const ShaderConstantOverrides overrides(
      "0F99810F072BF0FC:c47.z*rsx,c47.w*rsy,c77.x*0.5;12:c3.xw=1");
  const auto& shadow = *overrides.Find(kShader);

  SECTION("rsx and rsy multiply by the draw resolution scale per axis") {
    f32 value[4] = {1.0f, 2.0f, 0.03125f, 0.03125f};
    ShaderConstantOverrides::ApplyToConstant(shadow, 47, value, 3.0f, 2.0f);
    CHECK(value[0] == 1.0f);
    CHECK(value[1] == 2.0f);
    CHECK(value[2] == 0.09375f);
    CHECK(value[3] == 0.0625f);
  }

  SECTION("a number factor multiplies only the named components") {
    f32 value[4] = {0.002f, 9.0f, 9.0f, 9.0f};
    ShaderConstantOverrides::ApplyToConstant(shadow, 77, value, 3.0f, 3.0f);
    CHECK(value[0] == 0.001f);
    CHECK(value[1] == 9.0f);
  }

  SECTION("constants without ops are untouched") {
    f32 value[4] = {5.0f, 5.0f, 5.0f, 5.0f};
    ShaderConstantOverrides::ApplyToConstant(shadow, 48, value, 3.0f, 3.0f);
    CHECK(value[0] == 5.0f);
    CHECK(value[3] == 5.0f);
  }

  SECTION("= sets the value") {
    const auto& set = *overrides.Find(0x12);
    f32 value[4] = {5.0f, 5.0f, 5.0f, 5.0f};
    ShaderConstantOverrides::ApplyToConstant(set, 3, value, 1.0f, 1.0f);
    CHECK(value[0] == 1.0f);
    CHECK(value[1] == 5.0f);
    CHECK(value[2] == 5.0f);
    CHECK(value[3] == 1.0f);
  }
}

REX_TEST_CASE("ShaderConstantOverrides::ApplyToPacked to packed constants",
              "[gpu][constant_overrides]") {
  // Constants in different 64-bit words of the usage map, one of them unused by the shader.
  const ShaderConstantOverrides overrides("1:c47.z*2,c77.x*0.5,c200.y=7,c5.x=9");
  const auto& entry = *overrides.Find(1);

  // The shader uses c2, c47, c64, c77 and c200 (not c5), packed in that order.
  u64 map[4] = {};
  const u32 used[] = {2, 47, 64, 77, 200};
  for (u32 constant : used) {
    Set(map, constant);
  }
  std::vector<f32> packed(4 * 5);
  for (size_t i = 0; i < packed.size(); ++i) {
    packed[i] = 1.0f;
  }
  ShaderConstantOverrides::ApplyToPacked(entry, packed.data(), map, 3.0f, 3.0f);

  CHECK(packed[0 * 4 + 2] == 1.0f);  // c2: no op
  CHECK(packed[1 * 4 + 2] == 2.0f);  // c47.z
  CHECK(packed[1 * 4 + 0] == 1.0f);
  CHECK(packed[2 * 4 + 0] == 1.0f);  // c64: no op
  CHECK(packed[3 * 4 + 0] == 0.5f);  // c77.x
  CHECK(packed[4 * 4 + 1] == 7.0f);  // c200.y
  // c5 isn't in the shader's map, so nothing was written for it anywhere.
  for (size_t i = 0; i < packed.size(); ++i) {
    CHECK(packed[i] != 9.0f);
  }
}

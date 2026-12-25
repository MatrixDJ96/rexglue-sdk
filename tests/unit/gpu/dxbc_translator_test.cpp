/**
 * @file        tests/unit/gpu/dxbc_translator_test.cpp
 * @brief       The DXBC translator builds in unit_tests and its shader code walks whole.
 *
 * @copyright   Copyright (c) 2026 Rien Gupta <rgupta9@scu.edu>
 *              All rights reserved.
 *
 * @license     BSD 3-Clause License
 *              See LICENSE file in the project root for full license text.
 */

#include "rex_test.h"

#include <cstdint>
#include <cstring>
#include <utility>
#include <vector>

#include <rex/settings_registry.h>
#include <rex/types.h>
#include <rex/xenos/state.h>
#include <rex/xenos/ucode.h>

#include "dxbc_translate_fixture.h"
#include "gpu/xenos/format/dxbc.h"
#include "gpu/xenos/xenos_settings.h"
#include "ucode_corpus.h"

namespace {

using rex::u32;
using rex::u8;

struct XenosOwner : rex::gpu::XenosSettings {
  XenosOwner() { REQUIRE(REX_SETTINGS().Register(*this)); }
  ~XenosOwner() { REX_SETTINGS().Unregister(*this); }
};

bool StartsWithDXBC(const std::vector<u8>& bytes) {
  return bytes.size() >= 4 && std::memcmp(bytes.data(), "DXBC", 4) == 0;
}

/** A container of one SHEX chunk that holds custom data of one dword, then ret. */
std::vector<u8> HandBuiltContainer() {
  namespace dxbc = rex::gpu::dxbc;
  const u32 code[] = {
      dxbc::VersionToken(dxbc::ProgramType::kPixelShader, 5, 1),
      6,
      u32{std::to_underlying(dxbc::Opcode::kCustomData)} |
          (u32{std::to_underlying(dxbc::CustomDataClass::kComment)} << 11),
      3,
      0x12345678,
      dxbc::OpcodeToken(dxbc::Opcode::kRet, 0),
  };
  std::vector<u32> words(sizeof(dxbc::ContainerHeader) / sizeof(u32) + 1);
  auto& header = *reinterpret_cast<dxbc::ContainerHeader*>(words.data());
  header.InitializeIdentification();
  header.blob_count = 1;
  words.back() = static_cast<u32>(words.size() * sizeof(u32));
  words.push_back(std::to_underlying(dxbc::BlobHeader::FourCC::kShaderEx));
  words.push_back(sizeof(code));
  words.insert(words.end(), std::begin(code), std::end(code));
  reinterpret_cast<dxbc::ContainerHeader*>(words.data())->size_bytes =
      static_cast<u32>(words.size() * sizeof(u32));
  std::vector<u8> bytes(words.size() * sizeof(u32));
  std::memcpy(bytes.data(), words.data(), bytes.size());
  return bytes;
}

/** exec_end of max eA, r0, r0 and max eM0, r0, r0. */
std::vector<u32> MemExportUcode() {
  using rex::xenos::ucode::ExportRegister;
  constexpr u32 kExecEnd = std::to_underlying(rex::xenos::ucode::ControlFlowOpcode::kExecEnd);
  constexpr u32 kMax = std::to_underlying(rex::xenos::ucode::AluVectorOpcode::kMax);
  std::vector<u32> ucode(9);
  ucode[0] = 1 | (2 << 12);
  ucode[1] = kExecEnd << 12;
  ucode[3] = std::to_underlying(ExportRegister::kExportAddress) | (1 << 15) | (0b1111 << 16);
  ucode[5] = (kMax << 24) | (u32{0b111} << 29);
  ucode[6] = std::to_underlying(ExportRegister::kExportData0) | (1 << 15) | (0b1111 << 16);
  ucode[8] = (kMax << 24) | (u32{0b111} << 29);
  return ucode;
}

}  // namespace

REX_TEST_CASE("A trivial pixel shader translates to DXBC in RTV and ROV modes", "[gpu]") {
  XenosOwner settings;
  const std::vector<u32> ucode = rex::test::BuildTrivialPixelUcode();
  const std::vector<u8> rtv =
      rex::test::TranslateDXBC(ucode, rex::xenos::ShaderType::kPixel, false, settings);
  const std::vector<u8> rov =
      rex::test::TranslateDXBC(ucode, rex::xenos::ShaderType::kPixel, true, settings);
  CHECK(StartsWithDXBC(rtv));
  CHECK(StartsWithDXBC(rov));

  const rex::test::DXBCShaderStats rtv_stats = rex::test::WalkDXBCShader(rtv);
  const rex::test::DXBCShaderStats rov_stats = rex::test::WalkDXBCShader(rov);
  REQUIRE(rtv_stats.found);
  REQUIRE(rov_stats.found);
  CHECK(rtv_stats.instruction_count >= 1);
  CHECK(rov_stats.instruction_count > rtv_stats.instruction_count);
}

REX_TEST_CASE("The DXBC walker counts every instruction of the chunk", "[gpu]") {
  SECTION("a hand-built chunk with custom data") {
    const rex::test::DXBCShaderStats stats = rex::test::WalkDXBCShader(HandBuiltContainer());
    REQUIRE(stats.found);
    CHECK(stats.instruction_count == 2);
    CHECK(stats.length_dwords == 6);
    CHECK(stats.walked_dwords == 6);
    CHECK(stats.opcodes.at(u32{std::to_underlying(rex::gpu::dxbc::Opcode::kCustomData)}) == 1);
    CHECK(stats.opcodes.at(u32{std::to_underlying(rex::gpu::dxbc::Opcode::kRet)}) == 1);
    CHECK(stats.sequence ==
          std::vector<u32>{u32{std::to_underlying(rex::gpu::dxbc::Opcode::kCustomData)},
                           u32{std::to_underlying(rex::gpu::dxbc::Opcode::kRet)}});
    CHECK(rex::test::CountOpcode(stats, rex::gpu::dxbc::Opcode::kRet) == 1);
    CHECK(rex::test::CountOpcode(stats, rex::gpu::dxbc::Opcode::kMul) == 0);
    CHECK(rex::test::FirstIndexOf(
              stats, {rex::gpu::dxbc::Opcode::kRet, rex::gpu::dxbc::Opcode::kCustomData}) == 0);
    CHECK(rex::test::LastIndexOf(
              stats, {rex::gpu::dxbc::Opcode::kRet, rex::gpu::dxbc::Opcode::kCustomData}) == 1);
    CHECK(rex::test::FirstIndexOf(stats, {rex::gpu::dxbc::Opcode::kMul}) == SIZE_MAX);
    CHECK(rex::test::LastIndexOf(stats, {rex::gpu::dxbc::Opcode::kMul}) == SIZE_MAX);
  }

  SECTION("translated shaders") {
    XenosOwner settings;
    const std::vector<u32> vertex = rex::test::BuildVertexUcode(16, 4);
    const std::vector<u32> pixel = rex::test::BuildPixelUcode(4, 32);
    const std::vector<u32> loop = rex::test::BuildLoopPixelUcode();
    const struct {
      const std::vector<u32>& ucode;
      rex::xenos::ShaderType type;
      bool rov;
    } shaders[] = {
        {vertex, rex::xenos::ShaderType::kVertex, false},
        {pixel, rex::xenos::ShaderType::kPixel, false},
        {pixel, rex::xenos::ShaderType::kPixel, true},
        {loop, rex::xenos::ShaderType::kPixel, true},
    };
    for (const auto& shader : shaders) {
      const rex::test::DXBCShaderStats stats = rex::test::WalkDXBCShader(
          rex::test::TranslateDXBC(shader.ucode, shader.type, shader.rov, settings));
      REQUIRE(stats.found);
      CHECK(stats.length_dwords > 2);
      CHECK(stats.walked_dwords == stats.length_dwords);
      u32 counted = 0;
      for (const auto& [opcode, count] : stats.opcodes) {
        counted += count;
      }
      CHECK(counted == stats.instruction_count);
    }
  }

  SECTION("a cut chunk stops short") {
    std::vector<u8> bytes = HandBuiltContainer();
    // The custom data claims 9 dwords, past the end of the chunk.
    const size_t custom_length = bytes.size() - 3 * sizeof(u32);
    const u32 length = 9;
    std::memcpy(bytes.data() + custom_length, &length, sizeof(length));
    const rex::test::DXBCShaderStats stats = rex::test::WalkDXBCShader(bytes);
    REQUIRE(stats.found);
    CHECK(stats.instruction_count == 0);
    CHECK(stats.walked_dwords < stats.length_dwords);
  }
}

REX_TEST_CASE("A pixel shader modification edit reaches the DXBC translation", "[gpu]") {
  XenosOwner settings;
  const std::vector<u32> ucode = rex::test::BuildTrivialPixelUcode();
  const rex::test::DXBCShaderStats generic = rex::test::WalkDXBCShader(
      rex::test::TranslateDXBC(ucode, rex::xenos::ShaderType::kPixel, false, settings));
  const rex::test::DXBCShaderStats premultiplied = rex::test::WalkDXBCShader(
      rex::test::TranslateDXBC(ucode, rex::xenos::ShaderType::kPixel, false, settings,
                               rex::gpu::GraphicsProvider::GPUVendorID::kNvidia,
                               [](rex::gpu::DXBCShaderTranslator::Modification& modification) {
                                 modification.pixel.rt0_premultiply_color_by_source_alpha = 1;
                               }));
  REQUIRE(generic.found);
  REQUIRE(premultiplied.found);
  CHECK(rex::test::CountOpcode(premultiplied, rex::gpu::dxbc::Opcode::kMul) ==
        rex::test::CountOpcode(generic, rex::gpu::dxbc::Opcode::kMul) + 1);
}

REX_TEST_CASE("A signed integer memexport adds the rounding bias to the value it rounds", "[gpu]") {
  using rex::gpu::dxbc::Opcode;
  XenosOwner settings;
  const rex::test::DXBCShaderStats stats = rex::test::WalkDXBCShader(
      rex::test::TranslateDXBC(MemExportUcode(), rex::xenos::ShaderType::kVertex, false, settings));
  REQUIRE(stats.found);
  u32 biases = 0;
  for (size_t i = 0; i + 1 < stats.sequence.size(); ++i) {
    // bfi bias, 31, 0, 0.5, value then add value, value, bias.
    const auto bfi = rex::test::InstructionDwords(stats, i);
    if (stats.sequence[i] != u32{std::to_underlying(Opcode::kBFI)} || bfi.size() < 5 ||
        bfi[3] != rex::test::kDXBCScalarImmediateToken || bfi[4] != 31) {
      continue;
    }
    ++biases;
    REQUIRE(stats.sequence[i + 1] == u32{std::to_underlying(Opcode::kAdd)});
    const auto add = rex::test::InstructionDwords(stats, i + 1);
    REQUIRE(add.size() == 7);
    CHECK(add[6] == bfi[2]);
    CHECK(add[4] != bfi[2]);
  }
  CHECK(biases != 0);
}

REX_TEST_CASE("A relative float constant index out of range reads 0 in DXBC", "[gpu]") {
  using rex::gpu::dxbc::Opcode;
  XenosOwner settings;
  // exec_end of max r1, c[5 + a0], r0.
  constexpr u32 kExecEnd = std::to_underlying(rex::xenos::ucode::ControlFlowOpcode::kExecEnd);
  constexpr u32 kMax = std::to_underlying(rex::xenos::ucode::AluVectorOpcode::kMax);
  std::vector<u32> ucode(6);
  ucode[0] = 1 | (1 << 12);
  ucode[1] = kExecEnd << 12;
  ucode[3] = 1 | (0b1111 << 16);
  ucode[4] = (u32{1} << 29) | (u32{1} << 31);
  ucode[5] = (5 << 16) | (kMax << 24) | (u32{1} << 29) | (u32{1} << 30);
  for (rex::xenos::ShaderType type :
       {rex::xenos::ShaderType::kVertex, rex::xenos::ShaderType::kPixel}) {
    const rex::test::DXBCShaderStats stats =
        rex::test::WalkDXBCShader(rex::test::TranslateDXBC(ucode, type, false, settings));
    REQUIRE(stats.found);
    REQUIRE(rex::test::CountOpcodeWithImmediate(stats, Opcode::kULT, 256) == 1);
    size_t compare = 0;
    while (stats.sequence[compare] != u32{std::to_underlying(Opcode::kULT)} ||
           rex::test::InstructionDwords(stats, compare).back() != 256) {
      ++compare;
    }
    // The comparison masks the index, then the constant the index selects.
    const auto in_range =
        rex::test::DecodeDXBCTempComponent(rex::test::InstructionDwords(stats, compare), 1);
    REQUIRE(in_range);
    REQUIRE(compare + 2 < stats.sequence.size());
    for (size_t i = compare + 1; i <= compare + 2; ++i) {
      CHECK(stats.sequence[i] == u32{std::to_underlying(Opcode::kAnd)});
      const auto mask = rex::test::InstructionDwords(stats, i);
      CHECK(rex::test::DecodeDXBCTempComponent(mask, mask.size() - 2) == in_range);
    }
  }
}

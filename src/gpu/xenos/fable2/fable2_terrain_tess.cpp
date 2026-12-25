/**
 * @file        gpu/xenos/fable2/fable2_terrain_tess.cpp
 *
 * @license     BSD 3-Clause License
 *              See LICENSE file in the project root for full license text.
 */

#include "gpu/xenos/fable2/fable2_terrain_tess.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <utility>
#include <vector>

#include <rex/xenos/fetch.h>
#include <rex/xenos/format.h>
#include "gpu/xenos/physical_memory.h"

namespace rex::gpu::fable2 {

namespace {

constexpr u32 kOutputBytes = 16;
constexpr u32 kVertexBytes = 192;
constexpr u32 kMaxVertices = 4096;

constexpr u32 kFloatConstantCount = 512;
constexpr u32 kShaderFloatConstantCount = 256;

/** One vertex of the shader, generated from its disassembly. */
template <typename ConstantFn, typename SampleFn>
void RunTerrainTessVS(f32 r[16][4], const ConstantFn& C, const SampleFn& sample) {
  bool p0 = false;
  f32 ps = 0.0f;
#include "gpu/xenos/fable2/fable2_terrain_tess_vs.inc"
}

f32 ReadBigEndianFloat(const u8* bytes) {
  u32 value;
  std::memcpy(&value, bytes, sizeof(value));
  value = rex::byte_swap(value);
  f32 result;
  std::memcpy(&result, &value, sizeof(result));
  return result;
}

}  // namespace

bool ComputeFable2TerrainTess(const xenos::RegisterFile& regs, IPhysicalMemory& memory,
                              const Shader& vertex_shader, u32& written_start,
                              u32& written_length) {
  const u32 constant_base = regs.Get<xenos::reg::SQ_VS_CONST>().base;
  if (constant_base + kShaderFloatConstantCount > kFloatConstantCount) {
    return false;
  }

  const xenos::MemExportStream stream = regs.GetMemExportStream(constant_base + 8);
  const auto draw_initiator = regs.Get<xenos::reg::VGT_DRAW_INITIATOR>();
  if (stream.const_0x1 != 0x1 || stream.const_0x4b0 != 0x4B0 || stream.const_0x96 != 0x96 ||
      stream.format != xenos::ColorFormat::k_32_32_32_32_FLOAT ||
      stream.endianness != xenos::Endian128::k8in32 ||
      draw_initiator.source_select != xenos::SourceSelect::kAutoIndex ||
      vertex_shader.GetVertexBindings().empty()) {
    return false;
  }
  const xenos::VertexFetch vertex_fetch =
      regs.GetVertexFetch(vertex_shader.GetVertexBindings()[0].fetch_constant);
  const xenos::TextureFetch texture_fetch = regs.GetTextureFetch(16);
  if (vertex_fetch.endian != xenos::Endian::k8in32 || texture_fetch.tiled ||
      (texture_fetch.format != xenos::TextureFormat::k_8 &&
       texture_fetch.format != xenos::TextureFormat::k_8_8_8_8)) {
    return false;
  }

  // The shader's 256 constants in a local array: read through the register
  // file they had to be loaded again after every store to a shader register,
  // as the compiler can't tell the two apart.
  f32 constants[kShaderFloatConstantCount][4];
  std::memcpy(
      constants,
      &regs.values[std::to_underlying(xenos::Register::SHADER_CONSTANT_000_X) + constant_base * 4],
      sizeof(constants));
  const auto lc = [&constants](u32 index, u32 component) { return constants[index][component]; };

  // The shader exports to element r0.x * c255.y, and r0.x includes the index offset.
  const u32 vertex_count = draw_initiator.num_indices;
  const u32 index_offset = regs.Get<xenos::reg::VGT_INDX_OFFSET>().indx_offset;
  const u64 vertex_end = static_cast<u64>(vertex_count) + index_offset;
  if (!vertex_count || vertex_count > kMaxVertices || lc(255, 0) != 0.0f || lc(255, 1) != 1.0f ||
      vertex_end > stream.index_count ||
      vertex_end * kVertexBytes > static_cast<u64>(vertex_fetch.size) * 4) {
    return false;
  }

  const bool four_channels = texture_fetch.format == xenos::TextureFormat::k_8_8_8_8;
  const u32 bytes_per_texel = four_channels ? 4 : 1;
  const u32 row_bytes = (static_cast<u32>(texture_fetch.pitch) << 5) * bytes_per_texel;
  const i32 width = static_cast<i32>(texture_fetch.size_2d.width) + 1;
  const i32 height = static_cast<i32>(texture_fetch.size_2d.height) + 1;
  const u8* vertices = GetPhysicalForRead(memory, vertex_fetch.address << 2,
                                          static_cast<u32>(vertex_end) * kVertexBytes);
  const u8* texels = GetPhysicalForRead(
      memory, static_cast<u32>(texture_fetch.base_address) << 12,
      static_cast<u32>(height - 1) * row_bytes + static_cast<u32>(width) * bytes_per_texel);
  const u32 destination_address =
      (static_cast<u32>(stream.base_address << 2) + index_offset * kOutputBytes) &
      kPhysicalAddressMask;
  const u32 destination_length = vertex_count * kOutputBytes;
  u8* destination = GetPhysicalForWrite(memory, destination_address, destination_length);
  if (!vertices || !texels || !destination) {
    return false;
  }

  const u32 swizzle = texture_fetch.swizzle;
  const auto sample = [&](f32 u, f32 v, u32 component) {
    const i32 x = std::clamp(static_cast<i32>(std::floor(u)), 0, width - 1);
    const i32 y = std::clamp(static_cast<i32>(std::floor(v)), 0, height - 1);
    const u8* texel =
        texels + static_cast<u32>(y) * row_bytes + static_cast<u32>(x) * bytes_per_texel;
    const u32 select = (swizzle >> (component * 3)) & 7;
    // 4 is 0 and 5 is 1. The unused 6 and 7 would read before the texel.
    if (select >= 4) {
      return select == 5 ? 1.0f : 0.0f;
    }
    u32 byte_value;
    if (four_channels) {
      // 32-bit big-endian texel, with red in the low byte.
      byte_value = texel[3 - select];
    } else {
      if (select != 0) {
        return select == 3 ? 1.0f : 0.0f;
      }
      byte_value = texel[0];
    }
    return static_cast<f32>(byte_value) / 255.0f;
  };

  static thread_local std::vector<u8> output;
  output.resize(destination_length);
  for (u32 vertex = 0; vertex < vertex_count; ++vertex) {
    const u32 index = vertex + index_offset;
    const u8* attributes = vertices + static_cast<size_t>(index) * kVertexBytes;
    f32 r[16][4] = {};
    const auto fetch = [&](u32 reg, u32 attribute, u32 count, u32 first) {
      for (u32 i = 0; i < count; ++i) {
        r[reg][first + i] = ReadBigEndianFloat(attributes + attribute * 16 + i * 4);
      }
    };
    fetch(13, 0, 4, 0);
    fetch(12, 1, 4, 0);
    fetch(11, 2, 4, 0);
    fetch(10, 3, 4, 0);
    fetch(5, 4, 3, 0);
    fetch(3, 5, 3, 0);
    fetch(4, 6, 3, 0);
    fetch(7, 7, 3, 0);
    fetch(9, 8, 3, 0);
    fetch(8, 9, 3, 0);
    fetch(0, 10, 3, 1);
    fetch(6, 11, 3, 0);
    r[0][0] = static_cast<f32>(index);
    RunTerrainTessVS(r, lc, sample);
    u8* element = output.data() + static_cast<size_t>(vertex) * kOutputBytes;
    for (u32 i = 0; i < 4; ++i) {
      u32 value;
      std::memcpy(&value, &r[1][i], sizeof(value));
      value = rex::byte_swap(value);
      std::memcpy(element + i * 4, &value, sizeof(value));
    }
  }
  std::memcpy(destination, output.data(), output.size());
  written_start = destination_address;
  written_length = destination_length;
  return true;
}

}  // namespace rex::gpu::fable2

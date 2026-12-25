/**
 * @file        gpu/xenos/shader_constant_overrides.h
 *
 * @brief       Per-shader float constant overrides (graphics enhancements without shader
 *              replacement).
 *
 * A guest pixel shader, identified by its ucode hash, gets selected float constant components
 * multiplied or replaced when its constant buffer is built. The guest register file is not
 * touched and the translated shader is unchanged, so pipelines, shader caches and anything that
 * hooks translated shaders by their bytecode (such as ReShade addons) are unaffected.
 *
 * Specification (setting `gpu.xenos.pixel_shader_constant_overrides`):
 *
 *   spec    := entry (';' entry)*
 *   entry   := HASH ':' op (',' op)*
 *   op      := 'c' INDEX '.' COMPONENTS ('*' | '=') factor
 *   factor  := NUMBER | 'rsx' | 'rsy'        draw resolution scale on the x / y axis
 *
 * Example: "0123456789ABCDEF:c47.z*rsx,c47.w*rsy,c77.x*0.5" (multiply c47.z and c47.w by the
 * draw resolution scale and halve c77.x for the pixel shader with ucode hash 0123456789ABCDEF)
 *
 * Whitespace is ignored. A malformed entry is skipped; GetMalformedCount() reports how many were.
 *
 * Implemented by the Direct3D 12 and Vulkan command processors.
 *
 * @license     BSD 3-Clause License
 *              See LICENSE file in the project root for full license text.
 */
#pragma once

#include <cctype>
#include <charconv>
#include <cstdlib>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include <rex/types.h>

namespace rex::gpu {

/** Reads a shader hash in hex, with or without 0x. Nothing when any other text is in it. */
inline std::optional<u64> ParseShaderHash(std::string_view text) {
  if (text.starts_with("0x") || text.starts_with("0X")) {
    text.remove_prefix(2);
  }
  u64 hash = 0;
  const char* const text_end = text.data() + text.size();
  const auto [end, error] = std::from_chars(text.data(), text_end, hash, 16);
  if (error != std::errc{} || end != text_end) {
    return std::nullopt;
  }
  return hash;
}

class ShaderConstantOverrides {
 public:
  enum class Factor : u8 { kNumber, kResolutionScaleX, kResolutionScaleY };

  struct Op {
    u32 constant;       /**< c0...c255 */
    u32 component_mask; /**< bit 0 = x ... bit 3 = w */
    bool assign;        /**< '=' instead of '*' */
    Factor factor;
    f32 number;
  };

  struct Entry {
    u64 ucode_hash;
    std::vector<Op> ops;
    u64 constant_bitmap[4] = {}; /**< constants touched by ops */
  };

  ShaderConstantOverrides() = default;

  explicit ShaderConstantOverrides(const std::string& text) {
    std::string compact;
    compact.reserve(text.size());
    for (char c : text) {
      if (!std::isspace(static_cast<unsigned char>(c))) {
        compact.push_back(c);
      }
    }
    size_t pos = 0;
    while (pos < compact.size()) {
      size_t end = compact.find(';', pos);
      if (end == std::string::npos) {
        end = compact.size();
      }
      if (end > pos) {
        Entry entry;
        if (ParseEntry(compact.substr(pos, end - pos), entry)) {
          entries_.push_back(std::move(entry));
        } else {
          ++malformed_count_;
        }
      }
      pos = end + 1;
    }
  }

  /** The number of skipped entries. */
  u32 GetMalformedCount() const { return malformed_count_; }

  bool IsEmpty() const { return entries_.empty(); }

  const Entry* Find(u64 ucode_hash) const {
    for (const Entry& entry : entries_) {
      if (entry.ucode_hash == ucode_hash) {
        return &entry;
      }
    }
    return nullptr;
  }

  /**
   * Applies the ops of `entry` to a packed float constant buffer: the constants marked in the
   * shader's usage bitmap `map`, copied in ascending order, 4 floats each (the layout the
   * backends upload).
   */
  static void ApplyToPacked(const Entry& entry, f32* packed, const u64 (&map)[4],
                            f32 resolution_scale_x, f32 resolution_scale_y) {
    u32 packed_index = 0;
    for (u32 i = 0; i < 4; ++i) {
      u64 bits = map[i];
      u64 touched = bits & entry.constant_bitmap[i];
      while (touched) {
        u32 bit = 0;
        while (!(touched & (u64{1} << bit))) {
          ++bit;
        }
        // Position in the packed buffer: constants used before this one.
        u64 below = bits & ((u64{1} << bit) - 1);
        u32 offset = packed_index;
        for (; below; below &= below - 1) {
          ++offset;
        }
        ApplyToConstant(entry, (i << 6) + bit, packed + 4 * static_cast<size_t>(offset),
                        resolution_scale_x, resolution_scale_y);
        touched &= touched - 1;
      }
      for (; bits; bits &= bits - 1) {
        ++packed_index;
      }
    }
  }

  /** Applies the ops of `entry` that target `constant` to the float4 `value`. */
  static void ApplyToConstant(const Entry& entry, u32 constant, f32* value, f32 resolution_scale_x,
                              f32 resolution_scale_y) {
    if (!(entry.constant_bitmap[constant >> 6] & (u64{1} << (constant & 63)))) {
      return;
    }
    for (const Op& op : entry.ops) {
      if (op.constant != constant) {
        continue;
      }
      f32 factor = op.number;
      if (op.factor == Factor::kResolutionScaleX) {
        factor = resolution_scale_x;
      } else if (op.factor == Factor::kResolutionScaleY) {
        factor = resolution_scale_y;
      }
      for (u32 i = 0; i < 4; ++i) {
        if (op.component_mask & (1u << i)) {
          value[i] = op.assign ? factor : value[i] * factor;
        }
      }
    }
  }

 private:
  static bool ParseOp(const std::string& s, Op& op) {
    // c<index>.<components><*|=><factor>
    if (s.size() < 5 || (s[0] != 'c' && s[0] != 'C')) {
      return false;
    }
    char* end = nullptr;
    unsigned long index = std::strtoul(s.c_str() + 1, &end, 10);
    if (end == s.c_str() + 1 || index > 255 || *end != '.') {
      return false;
    }
    op.constant = static_cast<u32>(index);
    op.component_mask = 0;
    const char* p = end + 1;
    for (; *p == 'x' || *p == 'y' || *p == 'z' || *p == 'w'; ++p) {
      static const char kComponents[] = "xyzw";
      op.component_mask |= 1u << static_cast<u32>(std::string(kComponents).find(*p));
    }
    if (!op.component_mask || (*p != '*' && *p != '=')) {
      return false;
    }
    op.assign = *p == '=';
    std::string factor(p + 1);
    if (factor == "rsx") {
      op.factor = Factor::kResolutionScaleX;
      op.number = 1.0f;
    } else if (factor == "rsy") {
      op.factor = Factor::kResolutionScaleY;
      op.number = 1.0f;
    } else {
      char* number_end = nullptr;
      op.number = std::strtof(factor.c_str(), &number_end);
      if (factor.empty() || *number_end != '\0') {
        return false;
      }
      op.factor = Factor::kNumber;
    }
    return true;
  }

  static bool ParseEntry(const std::string& s, Entry& entry) {
    size_t colon = s.find(':');
    if (colon == std::string::npos || colon == 0) {
      return false;
    }
    std::string hash = s.substr(0, colon);
    char* end = nullptr;
    entry.ucode_hash = std::strtoull(hash.c_str(), &end, 16);
    if (*end != '\0') {
      return false;
    }
    size_t pos = colon + 1;
    while (pos <= s.size()) {
      size_t comma = s.find(',', pos);
      if (comma == std::string::npos) {
        comma = s.size();
      }
      Op op;
      if (!ParseOp(s.substr(pos, comma - pos), op)) {
        return false;
      }
      entry.ops.push_back(op);
      entry.constant_bitmap[op.constant >> 6] |= u64{1} << (op.constant & 63);
      pos = comma + 1;
    }
    return !entry.ops.empty();
  }

  std::vector<Entry> entries_;
  u32 malformed_count_ = 0;
};

}  // namespace rex::gpu

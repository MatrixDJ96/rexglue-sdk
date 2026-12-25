/**
 * @file        tests/unit/gpu/color_grade_test.cpp
 * @brief       The color grade a title sets and the shader that applies it.
 *
 * @copyright   Copyright (c) 2026 Tom Clay <tomc@tctechstuff.com>
 *              All rights reserved.
 *
 * @license     BSD 3-Clause License
 *              See LICENSE file in the project root for full license text.
 */

#include "rex_test.h"

#include <string>

#include <glslang/Public/ShaderLang.h>

#include <rex/gpu/color_grade.h>

#include "gpu/xenos/vulkan/color_grade_glsl.h"

REX_TEST_CASE("Only an enabled color grade reaches the driver", "[gpu]") {
  CHECK_FALSE(rex::gpu::GetSwapColorGrade());
  rex::gpu::SwapColorGrade grade;
  grade.contrast = 1.5f;
  rex::gpu::SetSwapColorGrade(grade);
  CHECK_FALSE(rex::gpu::GetSwapColorGrade());
  grade.enabled = true;
  rex::gpu::SetSwapColorGrade(grade);
  REQUIRE(rex::gpu::GetSwapColorGrade());
  CHECK(rex::gpu::GetSwapColorGrade()->contrast == 1.5f);
  rex::gpu::SetSwapColorGrade({});
  CHECK_FALSE(rex::gpu::GetSwapColorGrade());
}

REX_TEST_CASE("The color grade shader compiles for both swap image formats", "[gpu]") {
  glslang::InitializeProcess();
  for (const char* format : {"rgb10_a2", "rgba16f"}) {
    INFO(format);
    const std::string source = rex::gpu::vulkan::GetSwapColorGradeComputeSource(format);
    const char* const text = source.c_str();
    TBuiltInResource resources{};
    resources.maxComputeWorkGroupSizeX = 1024;
    resources.maxComputeWorkGroupSizeY = 1024;
    resources.maxComputeWorkGroupSizeZ = 64;
    resources.limits.generalUniformIndexing = true;
    glslang::TShader shader(EShLangCompute);
    shader.setStrings(&text, 1);
    shader.setEnvInput(glslang::EShSourceGlsl, EShLangCompute, glslang::EShClientVulkan, 100);
    shader.setEnvClient(glslang::EShClientVulkan, glslang::EShTargetVulkan_1_0);
    shader.setEnvTarget(glslang::EShTargetSpv, glslang::EShTargetSpv_1_0);
    const bool parsed = shader.parse(&resources, 450, false, EShMsgVulkanRules);
    INFO(shader.getInfoLog());
    CHECK(parsed);
  }
  glslang::FinalizeProcess();
}

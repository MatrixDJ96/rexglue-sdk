# rexgpu-xenos-base, the shared Xenos code, and the null, Vulkan and D3D12 driver modules

set(REXGPU_XENOS_BASE_SOURCES
    pipeline/shader/shader.cpp
    sampler_info.cpp
    xenos_graphics_driver_base.cpp
    command_processor.cpp
    draw_extent_estimator.cpp
    draw_state.cpp
    fable2/clear_4x.cpp
    fable2/fable2_skinning.cpp
    fable2/fable2_terrain_tess.cpp
    frame_dump.cpp
    frame_limiter.cpp
    host_perf_log.cpp
    index_conversion.cpp
    primitive_processor.cpp
    pipeline/render_target/cache.cpp
    shared_memory.cpp
    tile_merge.cpp
    pipeline/texture/cache.cpp
    host/imgui_overlay.cpp
    host/surface.cpp
    host/xenos_presentation.cpp
    pipeline/shader/interpreter.cpp
    pipeline/shader/translator.cpp
    pipeline/shader/translator_disasm.cpp
)

# SPIR-V shader translation
set(REXGPU_XENOS_SPIRV_SOURCES
    pipeline/shader/spirv_builder.cpp
    pipeline/shader/spirv.cpp
    pipeline/shader/spirv_translator.cpp
    pipeline/shader/spirv_translator_alu.cpp
    pipeline/shader/spirv_translator_fetch.cpp
    pipeline/shader/spirv_translator_memexport.cpp
    pipeline/shader/spirv_translator_rb.cpp
)

# Vulkan driver
set(REXGPU_XENOS_VULKAN_SOURCES
    vulkan/vulkan_xenos_graphics_driver.cpp
    vulkan/vulkan_xenos_provider.cpp
    vulkan/deferred_command_buffer.cpp
    vulkan/direct_resolve_glsl.cpp
    vulkan/command_processor.cpp
    vulkan/pipeline_cache.cpp
    vulkan/primitive_processor.cpp
    vulkan/render_target_cache.cpp
    vulkan/shader.cpp
    vulkan/shared_memory.cpp
    vulkan/tessellation_glsl.cpp
    vulkan/texture_cache.cpp
)

# D3D12 driver
if (REXGLUE_GPU_D3D12)
  set(REXGPU_XENOS_DXBC_THIRDPARTY_SOURCES ${REXGLUE_ROOT}/thirdparty/dxbc/DXBCChecksum.cpp)

  set(REXGPU_XENOS_DXBC_SOURCES
      pipeline/shader/dxbc.cpp pipeline/shader/dxbc_translator.cpp
      pipeline/shader/dxbc_translator_alu.cpp pipeline/shader/dxbc_translator_fetch.cpp
      pipeline/shader/dxbc_translator_memexport.cpp pipeline/shader/dxbc_translator_om.cpp
  )

  set(REXGPU_XENOS_D3D12_SOURCES
      d3d12/d3d12_xenos_graphics_driver.cpp
      d3d12/d3d12_xenos_provider.cpp
      d3d12/command_processor.cpp
      d3d12/primitive_processor.cpp
      d3d12/render_target_cache.cpp
      d3d12/shader.cpp
      d3d12/shared_memory.cpp
      d3d12/texture_cache.cpp
      d3d12/deferred_command_list.cpp
      d3d12/pipeline_cache.cpp
  )
endif ()

set(REXGPU_XENOS_HOST_SOURCES host/graphics_upload_buffer_pool.cpp host/fixed_point.cpp
                              host/immediate_drawer.cpp host/presenter.cpp host/renderdoc_api.cpp
)

set(REXGPU_XENOS_HOST_VULKAN_SOURCES
    host/vulkan/linked_type_descriptor_set_allocator.cpp
    host/vulkan/vulkan_moltenvk.cpp
    host/vulkan/single_layout_descriptor_set_pool.cpp
    host/vulkan/ui_sampler.cpp
    host/vulkan/vulkan_device.cpp
    host/vulkan/vulkan_immediate_drawer.cpp
    host/vulkan/vulkan_instance.cpp
    host/vulkan/vulkan_mem_alloc.cpp
    host/vulkan/vulkan_presenter.cpp
    host/vulkan/vulkan_provider.cpp
    host/vulkan/vulkan_submission_tracker.cpp
    host/vulkan/vulkan_upload_buffer_pool.cpp
    host/vulkan/vulkan_objects.cpp
)

list(APPEND REXGPU_XENOS_BASE_SOURCES ${REXGPU_XENOS_HOST_SOURCES})

set(REXGPU_XENOS_VULKAN_ALL ${REXGPU_XENOS_VULKAN_SOURCES} ${REXGPU_XENOS_SPIRV_SOURCES}
                            ${REXGPU_XENOS_HOST_VULKAN_SOURCES}
)

if (REXGLUE_GPU_D3D12)
  set(REXGPU_XENOS_HOST_D3D12_SOURCES
      host/d3d12/d3d12_cpu_descriptor_pool.cpp
      host/d3d12/d3d12_descriptor_heap_pool.cpp
      host/d3d12/d3d12_immediate_drawer.cpp
      host/d3d12/d3d12_presenter.cpp
      host/d3d12/d3d12_provider.cpp
      host/d3d12/d3d12_submission_tracker.cpp
      host/d3d12/d3d12_upload_buffer_pool.cpp
      host/d3d12/d3d12_objects.cpp
  )
  set(REXGPU_XENOS_D3D12_ALL ${REXGPU_XENOS_DXBC_THIRDPARTY_SOURCES} ${REXGPU_XENOS_DXBC_SOURCES}
                             ${REXGPU_XENOS_D3D12_SOURCES} ${REXGPU_XENOS_HOST_D3D12_SOURCES}
  )
endif ()

set(REXGPU_XENOS_INCLUDE_DIRS ${REXGLUE_ROOT}/src ${PROJECT_BINARY_DIR}/include
                              ${REXGLUE_ROOT}/thirdparty/renderdoc ${REXGLUE_ROOT}
)

set(REXGPU_XENOS_PCH_HEADERS
    <unordered_map>
    <rex/math.h>
    <rex/memory.h>
    <rex/xenos/fetch.h>
    <rex/xenos/format.h>
    <rex/xenos/packet.h>
    <rex/xenos/state.h>
    <rex/xenos/register.h>
    <rex/xenos/ucode.h>
    <gpu/xenos/pipeline/shader/shader.h>
)

# Adds a Xenos driver library exported as rex::<export_name>.
function (rexgpu_xenos_library target export_name description)
  add_library(${target} SHARED ${ARGN})
  rexglue_link_host_allocator(${target})
  add_library(rex::${export_name} ALIAS ${target})
  set_target_properties(
    ${target}
    PROPERTIES EXPORT_NAME ${export_name}
               CXX_VISIBILITY_PRESET hidden
               VISIBILITY_INLINES_HIDDEN ON
  )
  rexglue_add_version_resource(${target} DESCRIPTION "${description}")
  target_include_directories(${target} PRIVATE ${REXGPU_XENOS_INCLUDE_DIRS})
  rex_target_pch(${target} ${REXGPU_XENOS_PCH_HEADERS})
  if (UNIX
      AND NOT APPLE
      AND NOT REXGLUE_ENABLE_TSAN
      AND NOT REXGLUE_ENABLE_SANITIZERS
  )
    target_link_options(${target} PRIVATE -Wl,--no-undefined)
  endif ()
endfunction ()

add_library(rexgpu-xenos-base STATIC ${REXGPU_XENOS_BASE_SOURCES})
add_library(rex::gpu-xenos-base ALIAS rexgpu-xenos-base)
set_target_properties(
  rexgpu-xenos-base
  PROPERTIES EXPORT_NAME gpu-xenos-base
             CXX_VISIBILITY_PRESET hidden
             VISIBILITY_INLINES_HIDDEN ON
             POSITION_INDEPENDENT_CODE ON
)
target_compile_definitions(rexgpu-xenos-base PRIVATE REX_BUILDING_GPU_XENOS)
target_include_directories(rexgpu-xenos-base PRIVATE ${REXGPU_XENOS_INCLUDE_DIRS})
rex_target_pch(rexgpu-xenos-base ${REXGPU_XENOS_PCH_HEADERS})
target_link_libraries(rexgpu-xenos-base PUBLIC rexbase rexxenos rexgpu renderdoc xxHash::xxhash)
if (WIN32)
  target_link_libraries(rexgpu-xenos-base PUBLIC dxgi)
endif ()

# Fable II's terrain tessellation, four vertices at a time. The four-lane form of
# fable2/fable2_terrain_tess_vs.inc is generated here, so it always matches the scalar one. Without
# Python only the scalar path is built.
find_package(Python3 COMPONENTS Interpreter)
if (Python3_Interpreter_FOUND)
  set(REXGPU_XENOS_TERRAIN_SCRIPT "${REXGLUE_ROOT}/tools/generate_terrain_tess_simd.py")
  set(REXGPU_XENOS_TERRAIN_SCALAR_INC
      "${CMAKE_CURRENT_SOURCE_DIR}/fable2/fable2_terrain_tess_vs.inc"
  )
  set(REXGPU_XENOS_TERRAIN_SIMD_DIR "${CMAKE_CURRENT_BINARY_DIR}/generated/fable2")
  set(REXGPU_XENOS_TERRAIN_SIMD_INC
      "${REXGPU_XENOS_TERRAIN_SIMD_DIR}/fable2_terrain_tess_vs_simd.inc"
  )
  add_custom_command(
    OUTPUT ${REXGPU_XENOS_TERRAIN_SIMD_INC}
    COMMAND ${Python3_EXECUTABLE} ${REXGPU_XENOS_TERRAIN_SCRIPT} --source
            ${REXGPU_XENOS_TERRAIN_SCALAR_INC} --output ${REXGPU_XENOS_TERRAIN_SIMD_INC}
    DEPENDS ${REXGPU_XENOS_TERRAIN_SCRIPT} ${REXGPU_XENOS_TERRAIN_SCALAR_INC}
    COMMENT "Generating fable2_terrain_tess_vs_simd.inc"
    VERBATIM
  )
  # As a source of the target, it is generated before anything of the target compiles.
  target_sources(rexgpu-xenos-base PRIVATE ${REXGPU_XENOS_TERRAIN_SIMD_INC})
  target_include_directories(rexgpu-xenos-base PRIVATE ${REXGPU_XENOS_TERRAIN_SIMD_DIR})
  # For the whole target, because the precompiled header needs the same definitions.
  target_compile_definitions(rexgpu-xenos-base PRIVATE REX_FABLE2_TERRAIN_TESS_SIMD=1)
  set_source_files_properties(
    fable2/fable2_terrain_tess.cpp PROPERTIES OBJECT_DEPENDS "${REXGPU_XENOS_TERRAIN_SIMD_INC}"
  )
else ()
  message(STATUS "Python 3 not found: Fable II's terrain tessellation has only its scalar path")
endif ()

rexgpu_xenos_library(
  rexgpu-xenos-null gpu-xenos-null "ReXGlue null Xenos GPU" null/null_xenos_provider.cpp
  null/null_xenos_graphics_driver.cpp null/null_command_processor.cpp
)
target_compile_definitions(rexgpu-xenos-null PRIVATE REX_GPU_XENOS_STATIC)
target_link_libraries(rexgpu-xenos-null PRIVATE rexgpu-xenos-base)

rexgpu_xenos_library(
  rexgpu-xenos-vulkan gpu-xenos-vulkan "ReXGlue Xenos GPU emulation on Vulkan"
  ${REXGPU_XENOS_VULKAN_ALL}
)
target_compile_definitions(rexgpu-xenos-vulkan PRIVATE REX_GPU_XENOS_STATIC)
target_link_libraries(
  rexgpu-xenos-vulkan
  PRIVATE rexgpu-xenos-base
          rexgpu
          renderdoc
          xxHash::xxhash
          glslang::SPIRV
          glslang
          MachineIndependent
          GenericCodeGen
          OSDependent
          OGLCompiler
          rex-vma
          rex-vulkan-headers
)

if (REXGLUE_GPU_D3D12)
  rexgpu_xenos_library(
    rexgpu-xenos-d3d12 gpu-xenos-d3d12 "ReXGlue Xenos GPU emulation on Direct3D 12"
    ${REXGPU_XENOS_D3D12_ALL}
  )
  target_compile_definitions(rexgpu-xenos-d3d12 PRIVATE REX_GPU_XENOS_STATIC)
  target_link_libraries(
    rexgpu-xenos-d3d12
    PRIVATE rexgpu-xenos-base
            rexgpu
            renderdoc
            xxHash::xxhash
            d3d12
            dxgi
            dxguid
            dxc-headers
  )
  if (REXGPU_XENOS_DXBC_THIRDPARTY_SOURCES)
    set_source_files_properties(
      ${REXGPU_XENOS_DXBC_THIRDPARTY_SOURCES} PROPERTIES SKIP_PRECOMPILE_HEADERS ON COMPILE_OPTIONS
                                                                                    -w
    )
  endif ()
endif ()

# ThinLTO and line tables for the libraries where the hot per draw code is
if (REXGLUE_LTO)
  if (WIN32)
    message(FATAL_ERROR "REXGLUE_LTO needs clang on a non-Windows platform")
  endif ()
  target_compile_options(rexgpu-xenos-base PRIVATE -flto=thin)
  # Interface, because whatever links the static library links bitcode.
  target_link_options(rexgpu-xenos-base INTERFACE -flto=thin -fuse-ld=lld)
  target_compile_options(rexgpu-xenos-null PRIVATE -flto=thin)
  target_compile_options(rexgpu-xenos-vulkan PRIVATE -flto=thin)
  # Extra flags for the LTO link, where the code is generated, such as -Wl,-mllvm,...
  if (REXGLUE_LTO_LINK_FLAGS)
    separate_arguments(_rexglue_lto_link_flags UNIX_COMMAND "${REXGLUE_LTO_LINK_FLAGS}")
    target_link_options(rexgpu-xenos-base INTERFACE ${_rexglue_lto_link_flags})
  endif ()
endif ()

# Line tables map the addresses of a sampling profiler to source lines (llvm-symbolizer on the
# unstripped library). They don't change the generated code.
if (REXGLUE_GPU_LINE_TABLES AND NOT WIN32)
  foreach (target rexgpu-xenos-base rexgpu-xenos-null rexgpu-xenos-vulkan)
    target_compile_options(${target} PRIVATE -gline-tables-only)
  endforeach ()
endif ()

cmake_minimum_required(VERSION 3.25)

project(
  rage9re
  VERSION 0.1.0
  DESCRIPTION "Rockstar Advanced Game Engine 9 reimplementation for Grand Theft Auto VI"
  LANGUAGES CXX
)

if(NOT MSVC)
  message(FATAL_ERROR "rage9re currently requires MSVC on 64-bit Windows.")
endif()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

option(RAGE9RE_WARNINGS_AS_ERRORS "Treat compiler warnings as errors" ON)
option(RAGE9RE_BUILD_TESTS "Build and register tests" ON)
set(
  RAGE9RE_PACKAGE_DIR
  ""
  CACHE PATH
        "Optional game package directory for integration tests"
)

set(rage9re_bundled_dxc "${PROJECT_SOURCE_DIR}/third_party/dxc/bin/x64/dxc.exe")
if(NOT RAGE9RE_DXC_EXECUTABLE AND EXISTS "${rage9re_bundled_dxc}")
  set(
    RAGE9RE_DXC_EXECUTABLE
    "${rage9re_bundled_dxc}"
    CACHE FILEPATH
    "Path to the DirectX Shader Compiler executable"
    FORCE
  )
endif()
if(NOT RAGE9RE_DXC_EXECUTABLE)
  find_program(RAGE9RE_DXC_EXECUTABLE NAMES dxc dxc.exe)
endif()
if(NOT RAGE9RE_DXC_EXECUTABLE)
  message(
    FATAL_ERROR
      "DirectX Shader Compiler was not found. Set RAGE9RE_DXC_EXECUTABLE or "
      "restore third_party/dxc."
  )
endif()

add_library(rage9re_project_options INTERFACE)
target_include_directories(
  rage9re_project_options
  INTERFACE
    "$<BUILD_INTERFACE:${PROJECT_SOURCE_DIR}/src>"
)
target_compile_definitions(
  rage9re_project_options
  INTERFACE UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN
)
target_compile_options(
  rage9re_project_options
  INTERFACE /W4 /permissive- /Zc:__cplusplus /utf-8
            "$<$<BOOL:${RAGE9RE_WARNINGS_AS_ERRORS}>:/WX>"
)

add_library(
  rage9re_core
  STATIC
  src/rage9re/core/common.cc
  src/rage9re/core/inflate.cc
  src/rage9re/core/sqlite.cc
  src/rage9re/core/xml.cc
)
target_link_libraries(rage9re_core PUBLIC rage9re_project_options)

add_library(
  rage9re_rage
  STATIC
  src/rage9re/rage/abc.cc
  src/rage9re/rage/archives.cc
  src/rage9re/rage/census.cc
  src/rage9re/rage/cipher.cc
  src/rage9re/rage/content.cc
  src/rage9re/rage/content_table.cc
  src/rage9re/rage/devices.cc
  src/rage9re/rage/drawable.cc
  src/rage9re/rage/exe_image.cc
  src/rage9re/rage/game_font.cc
  src/rage9re/rage/gfx.cc
  src/rage9re/rage/map_data.cc
  src/rage9re/rage/missions.cc
  src/rage9re/rage/rbf.cc
  src/rage9re/rage/story.cc
  src/rage9re/rage/style_sheet.cc
  src/rage9re/rage/text_bank.cc
  src/rage9re/rage/texture_database.cc
  src/rage9re/rage/texture_dictionary.cc
  src/rage9re/rage/texture_pools.cc
  src/rage9re/rage/toc.cc
  src/rage9re/rage/ui_flow.cc
  src/rage9re/rage/ui_resources.cc
  src/rage9re/rage/value_conversions.cc
  src/rage9re/rage/world_data.cc
  src/rage9re/rage/world_index.cc
)
target_link_libraries(rage9re_rage PUBLIC rage9re_core)

set(RAGE9RE_GENERATED_DIR "${PROJECT_BINARY_DIR}/generated")
file(MAKE_DIRECTORY "${RAGE9RE_GENERATED_DIR}/shaders")
include(cmake/CompileShaders.cmake)

add_library(rage9re_vulkan_headers INTERFACE)
target_include_directories(
  rage9re_vulkan_headers
  SYSTEM
  INTERFACE "${PROJECT_SOURCE_DIR}/third_party/vulkan_headers/include"
)

add_library(
  rage9re_gfx
  STATIC
  src/rage9re/gfx/blur_renderer.cc
  src/rage9re/gfx/model_renderer.cc
  src/rage9re/gfx/text_overlay.cc
  src/rage9re/gfx/vector_renderer.cc
  src/rage9re/gfx/vulkan.cc
  src/rage9re/gfx/world_renderer.cc
)
target_link_libraries(
  rage9re_gfx
  PUBLIC rage9re_vulkan_headers
  PRIVATE rage9re_core
)
target_include_directories(rage9re_gfx PRIVATE "${PROJECT_BINARY_DIR}")
add_dependencies(rage9re_gfx rage9re_shaders)

add_library(
  rage9re_scaleform
  STATIC
  src/rage9re/scaleform/avm2.cc
  src/rage9re/scaleform/gfx_runtime.cc
)
target_link_libraries(rage9re_scaleform PUBLIC rage9re_rage)

add_library(
  rage9re_game
  STATIC
  src/rage9re/game/boot_flow.cc
  src/rage9re/game/core_flow.cc
  src/rage9re/game/flow_json.cc
  src/rage9re/game/flow_runtime.cc
  src/rage9re/game/flow_tool.cc
  src/rage9re/game/fwui.cc
  src/rage9re/game/game_state.cc
  src/rage9re/game/gfx_player.cc
  src/rage9re/game/gfx_viewer.cc
  src/rage9re/game/hud.cc
  src/rage9re/game/hud_screen.cc
  src/rage9re/game/movie_player.cc
  src/rage9re/game/movie_view.cc
  src/rage9re/game/script_commands.cc
  src/rage9re/game/story_progress.cc
  src/rage9re/game/ui_images.cc
  src/rage9re/game/ui_tool.cc
  src/rage9re/game/window.cc
  src/rage9re/game/world_models.cc
  src/rage9re/game/world_tool.cc
  src/rage9re/game/world_view.cc
)
target_link_libraries(
  rage9re_game
  PUBLIC
    rage9re_core
    rage9re_rage
    rage9re_gfx
    rage9re_scaleform
)

add_executable(rage9re src/rage9re/game/main.cc)
target_link_libraries(
  rage9re
  PRIVATE
    rage9re_game
    user32
    gdi32
    shell32
    ole32
    xinput
    windowscodecs
    mfplay
)
target_link_options(rage9re PRIVATE /SUBSYSTEM:WINDOWS /ENTRY:wmainCRTStartup)

add_custom_target(
  rage9re_assets
  COMMAND
    "${CMAKE_COMMAND}" -E copy_directory
    "${PROJECT_SOURCE_DIR}/assets/data"
    "$<TARGET_FILE_DIR:rage9re>/assets/data"
  COMMENT "Copying runtime assets"
)
add_dependencies(rage9re rage9re_assets)

install(TARGETS rage9re RUNTIME DESTINATION .)
install(DIRECTORY assets/data DESTINATION assets)

if(RAGE9RE_BUILD_TESTS)
  enable_testing()
  find_package(Python3 COMPONENTS Interpreter)
  if(Python3_Interpreter_FOUND)
    add_test(
      NAME rage9re_cli_help
      COMMAND
        "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tests/test_cli_help.py"
        "$<TARGET_FILE:rage9re>"
    )
    if(RAGE9RE_PACKAGE_DIR)
      add_test(
        NAME rage9re_flow_json
        COMMAND
          "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tests/test_flow_json.py"
      )
      add_test(
        NAME rage9re_boot_flow_runtime
        COMMAND
          "${Python3_EXECUTABLE}"
          "${PROJECT_SOURCE_DIR}/tests/test_boot_flow_runtime.py"
      )
      set_tests_properties(
        rage9re_flow_json rage9re_boot_flow_runtime
        PROPERTIES
          ENVIRONMENT
            "RAGE9RE_EXE=$<TARGET_FILE:rage9re>;RAGE9RE_PACKAGE_DIR=${RAGE9RE_PACKAGE_DIR}"
          TIMEOUT 180
      )
    endif()
  endif()
endif()


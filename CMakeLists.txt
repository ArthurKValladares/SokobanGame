cmake_minimum_required(VERSION 3.25)

project(Sokoban3D VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(MSVC)
    # Keep the ZIP self-contained instead of requiring the Visual C++
    # Redistributable to be installed separately on a player's machine.
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
    # Avoid leaking machine-specific checkout paths through __FILE__ strings
    # and make binaries produced from different workspaces more reproducible.
    add_compile_options(
        /experimental:deterministic
        # CMake/MSBuild may compile a static library with /MP. /FS prevents
        # concurrent compiler instances from racing the shared Debug PDB.
        /FS
        "/pathmap:${CMAKE_SOURCE_DIR}=."
    )
    # The Visual Studio generator hands every source in a project to one cl.exe
    # invocation, which compiles them one after another unless /MP is given;
    # MSBuild's own parallelism is only across projects. sokoban_core alone is
    # ninety sources. Ninja already runs one cl.exe per source, where /MP is
    # redundant, so it is added for the Visual Studio generators only.
    if(CMAKE_GENERATOR MATCHES "^Visual Studio")
        add_compile_options(/MP)
    endif()
endif()

option(SOKOBAN_ENABLE_VALIDATION "Enable Vulkan validation layers in debug builds" ON)
option(SOKOBAN_SHIPPING_BUILD
    "Configure a player-facing, editor-free release package" OFF)
option(SOKOBAN_DEMO_BUILD
    "Configure a shipping package of the levels in demo/demo.json, to give to players" OFF)
option(SOKOBAN_ENABLE_DEVELOPER_TOOLS
    "Compile the ImGui workspace and content-editing tools in Debug and RelWithDebInfo" ON)
option(SOKOBAN_ENABLE_LTO
    "Enable interprocedural optimization for Release targets" OFF)
option(SOKOBAN_INSTALL_EXTERNAL_SYMBOLS
    "Install MSVC Program Database files in a separate symbols component" OFF)
option(SOKOBAN_ENABLE_SANITIZERS
    "Instrument Sokoban targets with AddressSanitizer, and with UndefinedBehaviorSanitizer where the compiler has it (not MSVC)" OFF)
option(SOKOBAN_ENABLE_CLANG_TIDY
    "Run the selected clang-tidy checks while compiling Sokoban targets" OFF)
option(SOKOBAN_WARNINGS_AS_ERRORS
    "Fail the build on any compiler warning in Sokoban's own targets" OFF)
option(SOKOBAN_PRECOMPILED_HEADERS
    "Precompile the standard headers every Sokoban library uses (off under clang-tidy)" ON)
option(SOKOBAN_BUILD_FUZZ_TESTS
    "Build libFuzzer harnesses for hostile serialized input" OFF)
option(SOKOBAN_INCREMENTAL_CONTENT
    "Skip unchanged content stages and cache compressed textures in the build tree" ON)

if(MSVC AND SOKOBAN_ENABLE_SANITIZERS)
    # cl refuses /fsanitize=address beside the /RTC checks that CMake puts in
    # every Debug build, and a flag cannot be taken back per target, so they
    # go from the whole tree here, before any directory is added. The linker
    # does not link ASan objects incrementally either; saying so avoids its
    # warning that it ignored /INCREMENTAL.
    foreach(sokoban_language IN ITEMS C CXX)
        string(REGEX REPLACE "[/-]RTC[1csu]+" ""
            CMAKE_${sokoban_language}_FLAGS_DEBUG
            "${CMAKE_${sokoban_language}_FLAGS_DEBUG}")
    endforeach()
    add_link_options(/INCREMENTAL:NO)
endif()

option(SOKOBAN_BUILD_TESTS "Build engine tests" ON)
option(SOKOBAN_BUILD_VULKAN_SMOKE_TESTS
    "Build the hidden-window Vulkan device and submission smoke test" ON)
option(SOKOBAN_HEADLESS_TESTS_ONLY
    "Configure only Vulkan-independent libraries and tests" OFF)
option(SOKOBAN_BUILD_INSTALLER
    "Build a per-user Inno Setup installer from the shipping runtime component" OFF)
option(SOKOBAN_SIGN_ARTIFACTS
    "Sign Windows release artifacts using a current-user certificate" OFF)
set(SOKOBAN_APP_PUBLISHER "Sokoban 3D" CACHE STRING
    "Publisher shown in Windows metadata and the installer")
set(SOKOBAN_SIGNING_CERTIFICATE_THUMBPRINT "" CACHE STRING
    "SHA-1 thumbprint of the current-user code-signing certificate")
set(SOKOBAN_SIGNING_TIMESTAMP_URL "http://timestamp.digicert.com" CACHE STRING
    "RFC 3161 timestamp URL passed to signtool")

if(SOKOBAN_HEADLESS_TESTS_ONLY)
    if(SOKOBAN_SHIPPING_BUILD OR SOKOBAN_BUILD_INSTALLER OR SOKOBAN_SIGN_ARTIFACTS)
        message(FATAL_ERROR
            "SOKOBAN_HEADLESS_TESTS_ONLY cannot be combined with shipping, installer, or signing options")
    endif()
    # A headless configuration is a test-only build contract. Keep these
    # values deterministic even when a reused cache previously enabled the
    # application or Vulkan smoke coverage.
    set(SOKOBAN_BUILD_TESTS ON CACHE BOOL "Build engine tests" FORCE)
    set(SOKOBAN_BUILD_VULKAN_SMOKE_TESTS OFF CACHE BOOL
        "Build the hidden-window Vulkan device and submission smoke test" FORCE)
    set(SOKOBAN_ENABLE_DEVELOPER_TOOLS OFF CACHE BOOL
        "Compile the ImGui workspace and content-editing tools in Debug and RelWithDebInfo" FORCE)
endif()

if((SOKOBAN_BUILD_INSTALLER OR SOKOBAN_SIGN_ARTIFACTS) AND NOT WIN32)
    message(FATAL_ERROR
        "SOKOBAN_BUILD_INSTALLER and SOKOBAN_SIGN_ARTIFACTS are Windows-only")
endif()

if(SOKOBAN_DEMO_BUILD)
    set(SOKOBAN_SHIPPING_BUILD ON CACHE BOOL
        "Configure a player-facing, editor-free release package" FORCE)
endif()

if(SOKOBAN_SHIPPING_BUILD)
    if(NOT MSVC)
        message(FATAL_ERROR
            "SOKOBAN_SHIPPING_BUILD currently packages external symbols with MSVC")
    endif()
    # The shipping preset is intentionally opinionated. It creates only the
    # player-facing Release configuration; tests and all authoring code live
    # in their normal Debug/CI configurations instead.
    set(CMAKE_CONFIGURATION_TYPES "Release" CACHE STRING
        "Supported build configurations" FORCE)
    set(SOKOBAN_ENABLE_VALIDATION OFF CACHE BOOL
        "Enable Vulkan validation layers in debug builds" FORCE)
    set(SOKOBAN_ENABLE_DEVELOPER_TOOLS OFF CACHE BOOL
        "Compile the ImGui workspace and content-editing tools in Debug and RelWithDebInfo" FORCE)
    set(SOKOBAN_BUILD_TESTS OFF CACHE BOOL
        "Build headless engine tests" FORCE)
    set(SOKOBAN_BUILD_VULKAN_SMOKE_TESTS OFF CACHE BOOL
        "Build the hidden-window Vulkan device and submission smoke test" FORCE)
    set(SOKOBAN_ENABLE_LTO ON CACHE BOOL
        "Enable interprocedural optimization for Release targets" FORCE)
    set(SOKOBAN_INSTALL_EXTERNAL_SYMBOLS ON CACHE BOOL
        "Install MSVC Program Database files in a separate symbols component" FORCE)
    set(SOKOBAN_INCREMENTAL_CONTENT OFF CACHE BOOL
        "Skip unchanged content stages and cache compressed textures in the build tree" FORCE)
endif()

# Keep the public class-layout flag, ImGui/application sources and source-content
# paths in agreement. RelWithDebInfo provides optimized authoring with symbols;
# Release and MinSizeRel stay player-facing even when the option is enabled.
set(SOKOBAN_DEVELOPER_TOOLS_ENABLED
    "$<AND:$<CONFIG:Debug,RelWithDebInfo>,$<BOOL:${SOKOBAN_ENABLE_DEVELOPER_TOOLS}>>")

if(MSVC AND SOKOBAN_INSTALL_EXTERNAL_SYMBOLS)
    # Keep full symbolic information out of the player package while still
    # producing a PDB that exactly matches the optimized executable.
    set(CMAKE_MSVC_DEBUG_INFORMATION_FORMAT
        "$<$<CONFIG:Release>:ProgramDatabase>"
        CACHE STRING "MSVC debug information format" FORCE)
    # Release PDB generation is shared by parallel compiler invocations in a
    # target. /FS serializes PDB access without giving up optimized symbols.
    add_compile_options("$<$<CONFIG:Release>:/FS>")
elseif(SOKOBAN_INSTALL_EXTERNAL_SYMBOLS)
    message(FATAL_ERROR
        "SOKOBAN_INSTALL_EXTERNAL_SYMBOLS currently requires MSVC PDB support")
endif()

if(NOT SOKOBAN_HEADLESS_TESTS_ONLY)
    find_package(Vulkan REQUIRED)
endif()
find_package(Threads REQUIRED)

add_library(sokoban_json INTERFACE)
target_include_directories(sokoban_json SYSTEM INTERFACE
    "${CMAKE_CURRENT_SOURCE_DIR}/third_party"
)

add_library(sokoban_stb INTERFACE)
target_include_directories(sokoban_stb SYSTEM INTERFACE
    "${CMAKE_CURRENT_SOURCE_DIR}/third_party/stb"
)

# Optimized in every configuration; see cmake/bc7enc16/CMakeLists.txt.
add_subdirectory(cmake/bc7enc16)

# cgltf is vendored rather than fetched, like every other third-party header
# here, so a fresh clone that skipped it should say what to do rather than
# failing later with a missing include from the middle of GltfMesh.cpp.
if(NOT EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/third_party/cgltf/cgltf.h")
    message(FATAL_ERROR
        "third_party/cgltf/cgltf.h is missing. Download cgltf.h and "
        "LICENSE.txt from https://github.com/jkuhlmann/cgltf (release v1.15, "
        "which is what this tree is written against) into third_party/cgltf/. "
        "Only the reader is needed; cgltf_write.h is not used.")
endif()
# SYSTEM, like sokoban_json and sokoban_stb. Upstream implementation units
# skip linting; the first-party adapters and sanitizer coverage stay enabled.
add_library(sokoban_cgltf INTERFACE)
target_include_directories(sokoban_cgltf SYSTEM INTERFACE
    "${CMAKE_CURRENT_SOURCE_DIR}/third_party/cgltf"
)

if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/third_party/SDL/CMakeLists.txt")
    set(SDL_SHARED OFF CACHE BOOL "Build SDL3 as a shared library" FORCE)
    set(SDL_STATIC ON CACHE BOOL "Build SDL3 as a static library" FORCE)
    set(SDL_TEST_LIBRARY OFF CACHE BOOL "Build the SDL3_test library" FORCE)
    set(SDL_TESTS OFF CACHE BOOL "Build SDL3 tests" FORCE)
    set(SDL_EXAMPLES OFF CACHE BOOL "Build SDL3 examples" FORCE)
    set(SDL_INSTALL OFF CACHE BOOL "Install SDL3" FORCE)
    add_subdirectory(third_party/SDL EXCLUDE_FROM_ALL)
else()
    find_package(SDL3 CONFIG REQUIRED)
endif()

set(SOKOBAN_IMGUI_SOURCES)
if(NOT SOKOBAN_HEADLESS_TESTS_ONLY
        AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/third_party/imgui/imgui.cpp")
    set(SOKOBAN_IMGUI_SOURCES
        "${CMAKE_CURRENT_SOURCE_DIR}/third_party/imgui/imgui.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/third_party/imgui/imgui_draw.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/third_party/imgui/imgui_tables.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/third_party/imgui/imgui_widgets.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/third_party/imgui/backends/imgui_impl_sdl3.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/third_party/imgui/backends/imgui_impl_vulkan.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/third_party/imgui/misc/cpp/imgui_stdlib.cpp"
    )
    # Vendored sources must still compile, but they are outside the scope of
    # the project's lint policy. SKIP_LINTING is honored by CMake 3.27+ (the
    # version available on the CI runner) for clang-tidy and other linters.
    set_source_files_properties(${SOKOBAN_IMGUI_SOURCES} PROPERTIES SKIP_LINTING ON)
    if(MSVC)
        set_source_files_properties(${SOKOBAN_IMGUI_SOURCES} PROPERTIES COMPILE_OPTIONS /W0)
    endif()
endif()

set(SHADER_SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/shaders")
set(SHADER_INCLUDE_DIR "${SHADER_SOURCE_DIR}/include")
set(CAMPAIGN_SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/campaign")

if(NOT SOKOBAN_HEADLESS_TESTS_ONLY)
find_program(GLSLC_EXECUTABLE glslc
    HINTS "$ENV{VULKAN_SDK}/Bin"
    REQUIRED
)

# Declarations shared by more than one shader - the GPU-side mirrors of
# GpuDrawInstance, SceneFrameUniform, GpuMaterial and GpuSkinningInstance -
# live here and are pulled in with #include rather than retyped per module.
#
# Globbed rather than listed because these are a build dependency, not a
# compilation unit: a header nobody lists is a shader that silently does not
# rebuild when the ABI under it changes, which is the same class of failure
# ShaderCatalog.hpp exists to prevent. CONFIGURE_DEPENDS re-globs so a new
# header is picked up without a manual reconfigure.
file(GLOB SHADER_INCLUDES CONFIGURE_DEPENDS "${SHADER_INCLUDE_DIR}/*.glsl")
set(SHADER_OUTPUT_DIR "${CMAKE_CURRENT_BINARY_DIR}/generated/shaders")

# Which shaders exist is sokoban::shaderCatalog's business, not this file's.
# Read the list back out of it rather than repeating it: the same list decides
# what gets compiled here, what ContentPipeline stages into the runtime asset
# tree, and what VulkanPipelineFactory loads, and a shader that reaches only
# some of those builds clean and then fails at launch. CMAKE_CONFIGURE_DEPENDS
# re-runs configure when the catalog changes, so a new shader is picked up
# without a manual reconfigure.
set(SHADER_CATALOG_HEADER
    "${CMAKE_CURRENT_SOURCE_DIR}/src/engine/render/ShaderCatalog.hpp")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
    "${SHADER_CATALOG_HEADER}")
file(READ "${SHADER_CATALOG_HEADER}" SHADER_CATALOG_TEXT)
string(REGEX MATCHALL "\"[A-Za-z0-9_]+\\.(vert|frag|comp)\\.glsl\""
    SHADER_CATALOG_NAMES "${SHADER_CATALOG_TEXT}")
list(LENGTH SHADER_CATALOG_NAMES SHADER_CATALOG_NAME_COUNT)
# The catalog's array deduces its own size, so there is no declared count to
# cross-check against - that check, and the regex that read the count out of
# the C++, are both gone. What is worth keeping is the guard against the
# match itself failing: zero names means the header was reformatted past what
# this regex understands, and the build would otherwise cheerfully compile no
# shaders at all and fail at launch.
if(SHADER_CATALOG_NAME_COUNT LESS 1)
    message(FATAL_ERROR
        "Found no shader filenames in ${SHADER_CATALOG_HEADER}. Every entry "
        "must be a plain quoted string literal ending in .vert.glsl or "
        ".frag.glsl or .comp.glsl; a name assembled from pieces is invisible here.")
endif()
set(SHADER_SOURCES)
foreach(quoted_shader_name IN LISTS SHADER_CATALOG_NAMES)
    string(REPLACE "\"" "" shader_catalog_name "${quoted_shader_name}")
    set(shader_catalog_path "${SHADER_SOURCE_DIR}/${shader_catalog_name}")
    # Say which file is missing and where it was named. Left to the custom
    # command's DEPENDS, this surfaces as "No rule to make target" from the
    # generator, which does not point at the catalog.
    if(NOT EXISTS "${shader_catalog_path}")
        message(FATAL_ERROR
            "${SHADER_CATALOG_HEADER} names ${shader_catalog_name}, but "
            "${shader_catalog_path} does not exist.")
    endif()
    list(APPEND SHADER_SOURCES "${shader_catalog_path}")
endforeach()
message(STATUS "Shader catalog: ${SHADER_CATALOG_NAME_COUNT} shaders")

# One list of glslc options for the build rule below and for the Debug
# application's shader hot reload, so a module recompiled while the game runs
# is the module the build would have produced.
#
# --target-env must match the device contract in VulkanDeviceContext (Vulkan
# 1.3). Declaring a newer environment lets glslc emit SPIR-V a conforming 1.3
# driver is allowed to reject.
#
# -O is deliberately not per-configuration. SHADER_OUTPUT_DIR has no $<CONFIG>
# component, so Debug and Release share one .spv tree; a config-dependent flag
# would bake in whichever config compiled first and never rebuild. Optimize
# always, and pass -g by hand when a specific shader needs to be stepped
# through.
set(SOKOBAN_GLSLC_FLAGS --target-env=vulkan1.3 -O -DMAX_SKIN_JOINTS=128)

set(SHADER_OUTPUTS)
foreach(shader_source IN LISTS SHADER_SOURCES)
    get_filename_component(shader_name "${shader_source}" NAME)
    set(shader_output "${SHADER_OUTPUT_DIR}/${shader_name}.spv")
    if(shader_name MATCHES "\\.vert\\.")
        set(shader_stage vertex)
    elseif(shader_name MATCHES "\\.frag\\.")
        set(shader_stage fragment)
    elseif(shader_name MATCHES "\\.comp\\.")
        set(shader_stage compute)
    else()
        message(FATAL_ERROR "Unknown shader stage for ${shader_name}")
    endif()
    list(APPEND SHADER_OUTPUTS "${shader_output}")
    add_custom_command(
        OUTPUT "${shader_output}"
        COMMAND "${CMAKE_COMMAND}" -E make_directory "${SHADER_OUTPUT_DIR}"
        COMMAND "${GLSLC_EXECUTABLE}" ${SOKOBAN_GLSLC_FLAGS} -fshader-stage=${shader_stage} -I "${SHADER_INCLUDE_DIR}" "${shader_source}" -o "${shader_output}"
        # Every shared header, not just this module's: glslc resolves
        # includes itself, so CMake has no view of which shader reads
        # which header. Depending on all of them rebuilds 16 small
        # modules when one changes, which costs about a second and
        # cannot leave a stale .spv behind.
        DEPENDS "${shader_source}" ${SHADER_INCLUDES}
        VERBATIM
    )
endforeach()

add_custom_target(sokoban_shaders DEPENDS ${SHADER_OUTPUTS})

# Read by the Debug application's shader hot reload (ShaderReloadPanel.cpp).
set(SOKOBAN_GLSLC_FLAG_INITIALIZERS)
foreach(flag IN LISTS SOKOBAN_GLSLC_FLAGS)
    string(APPEND SOKOBAN_GLSLC_FLAG_INITIALIZERS "    \"${flag}\",\n")
endforeach()
file(CONFIGURE
    OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/generated/ShaderToolchain.hpp"
    CONTENT [[#pragma once

// Generated by CMakeLists.txt: how this build compiles shaders.

#include <array>

namespace sokoban::shaderToolchain {

inline constexpr const char* glslc = "@GLSLC_EXECUTABLE@";
inline constexpr const char* sourceDirectory = "@SHADER_SOURCE_DIR@";
inline constexpr const char* includeDirectory = "@SHADER_INCLUDE_DIR@";
inline constexpr std::array flags {
@SOKOBAN_GLSLC_FLAG_INITIALIZERS@};

} // namespace sokoban::shaderToolchain
]]
    @ONLY)
endif()

# Warnings, and optionally the gate that makes them mean something.
#
# The flags below were on from the start; nothing enforced them, so a warning
# introduced today would have sat unnoticed among the rest. Measured before
# switching the gate on: compiling every file under src/ with GCC 11 and
# -Wall -Wextra -Wpedantic produced 942 warnings, 940 of them the one
# diagnostic suppressed below; the other two were fixed. So the gate costs
# nothing to keep green. CI and the dev/release presets treat warnings as
# errors; custom configurations can opt out while investigating a warning.
#
# That census is a floor, not a guarantee: CI builds on ubuntu-24.04 with the
# pinned GCC 13 and Clang 18 toolchains, both newer than the GCC
# that produced the count, and newer compilers know diagnostics older ones do
# not. The first CI run with this on is the real measurement.
# Anchor lint headers to this checkout's source directories. Escape regex
# metacharacters in paths and accept both separators on Windows; matching any
# directory named src would also select third_party/SDL/src.
set(SOKOBAN_FIRST_PARTY_HEADER_FILTER "${CMAKE_CURRENT_SOURCE_DIR}")
foreach(regex_character IN ITEMS "." "^" "$" "*" "+" "?" "(" ")" "[" "]" "{" "}" "|")
    string(REPLACE "${regex_character}" "\\${regex_character}"
        SOKOBAN_FIRST_PARTY_HEADER_FILTER "${SOKOBAN_FIRST_PARTY_HEADER_FILTER}")
endforeach()
string(REPLACE "/" "[/\\\\]" SOKOBAN_FIRST_PARTY_HEADER_FILTER
    "${SOKOBAN_FIRST_PARTY_HEADER_FILTER}")
set(SOKOBAN_FIRST_PARTY_HEADER_FILTER
    "^${SOKOBAN_FIRST_PARTY_HEADER_FILTER}[/\\\\](src|tools)[/\\\\]")

function(sokoban_enable_warnings target)
    if(MSVC)
        target_compile_options(${target} PRIVATE /W4 /permissive-)
        if(SOKOBAN_WARNINGS_AS_ERRORS)
            target_compile_options(${target} PRIVATE /WX)
        endif()
    else()
        # -Wshadow keeps GCC and Clang in step with MSVC, whose /W4 already
        # reports a local that hides another local, a parameter or a member.
        target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic -Wshadow)
        # /W4 also rejects a 64-bit integer handed to a 32-bit one, a size_t
        # passed as a uint32_t above all (C4267). Clang has a warning for
        # exactly that. GCC has only -Wconversion, which reports far more than
        # MSVC does, so a GCC build still lets these through.
        if(CMAKE_CXX_COMPILER_ID MATCHES "Clang")
            target_compile_options(${target} PRIVATE -Wshorten-64-to-32)
        endif()
        # GCC reports a missing initializer for every field a *designated*
        # initializer does not name. That is the initialization style this
        # codebase uses for Vulkan structs everywhere - `.sType = ...,
        # .flags = ...` with the rest deliberately value-initialized - so the
        # diagnostic fires about a thousand times and is right about none of
        # them. Clang and MSVC do not warn here. Suppressed rather than worked
        # around, because the alternative is naming every field of every
        # VkCreateInfo by hand.
        target_compile_options(${target} PRIVATE
            -Wno-missing-field-initializers)
        if(SOKOBAN_WARNINGS_AS_ERRORS)
            target_compile_options(${target} PRIVATE -Werror)
            if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
                # These four come from GCC's optimizer, not from the source:
                # it follows inlined standard-library code down a path the
                # program cannot take (a std::vector that is both empty and
                # indexed, a std::optional read on the branch where it has no
                # value) and reports what it finds there. They appear only in
                # optimized builds, move from line to line as inlining changes,
                # and every one that the Release and RelWithDebInfo jobs raised
                # was checked and found to be unreachable. They stay visible as
                # warnings; they just do not fail the build. Clang does not
                # know two of these names, hence the compiler check.
                target_compile_options(${target} PRIVATE
                    -Wno-error=array-bounds
                    -Wno-error=maybe-uninitialized
                    -Wno-error=stringop-overflow
                    -Wno-error=stringop-overread)
            endif()
        endif()
    endif()

    if(SOKOBAN_ENABLE_SANITIZERS)
        if(MSVC)
            # AddressSanitizer only: MSVC has no UndefinedBehaviorSanitizer and
            # its runtime does not look for leaks. The linker adds the runtime
            # by itself once an object carries ASan metadata.
            target_compile_options(${target} PRIVATE /fsanitize=address)
            # Only Sokoban's own targets are instrumented, as on Linux. The
            # standard library marks every object with whether its containers
            # are annotated for ASan, and the linker rejects a mix (LNK2038,
            # 'annotate_vector'), which is what instrumented code beside an
            # uninstrumented third-party library would be. Turning the
            # annotations off keeps the two alike. What is lost is the report
            # for an access between a container's size and its capacity;
            # reads and writes outside the allocation are still caught.
            target_compile_definitions(${target} PRIVATE
                _DISABLE_STL_ANNOTATION
                _DISABLE_VECTOR_ANNOTATION
                _DISABLE_STRING_ANNOTATION)
        elseif(CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
            target_compile_options(${target} PRIVATE
                -fsanitize=address,undefined
                -fno-omit-frame-pointer
            )
            target_link_options(${target} PRIVATE -fsanitize=address,undefined)
        else()
            message(FATAL_ERROR
                "SOKOBAN_ENABLE_SANITIZERS requires a Clang or GCC toolchain")
        endif()
    endif()

    if(SOKOBAN_ENABLE_CLANG_TIDY)
        if(CMAKE_VERSION VERSION_LESS "3.27")
            message(FATAL_ERROR
                "clang-tidy builds require CMake 3.27 or newer to exclude "
                "vendor implementation files with SKIP_LINTING")
        endif()
        if(NOT SOKOBAN_CLANG_TIDY_EXECUTABLE)
            find_program(SOKOBAN_CLANG_TIDY_EXECUTABLE NAMES clang-tidy)
        endif()
        if(NOT SOKOBAN_CLANG_TIDY_EXECUTABLE)
            message(FATAL_ERROR
                "SOKOBAN_ENABLE_CLANG_TIDY is ON but clang-tidy was not found")
        endif()
        # The check set, the reason for it and the measurement behind it live
        # in .clang-tidy at the repository root, not here - a list of checks
        # wants the room to say why each one is on the list. This deliberately
        # passes no -checks argument, because one would override that file.
        #
        # Accept both path separators: Windows diagnostics can use backslashes
        # even though CMake normalizes CMAKE_CURRENT_SOURCE_DIR to forward
        # slashes. A slash-only filter silently skips first-party headers.
        set(SOKOBAN_CLANG_TIDY_COMMAND
            "${SOKOBAN_CLANG_TIDY_EXECUTABLE}"
            "--header-filter=${SOKOBAN_FIRST_PARTY_HEADER_FILTER}"
        )
        set_property(TARGET ${target} PROPERTY CXX_CLANG_TIDY
            "${SOKOBAN_CLANG_TIDY_COMMAND}")
    endif()
endfunction()

if(SOKOBAN_ENABLE_LTO)
    include(CheckIPOSupported)
    check_ipo_supported(
        RESULT SOKOBAN_LTO_SUPPORTED
        OUTPUT SOKOBAN_LTO_ERROR
        LANGUAGES CXX)
    if(NOT SOKOBAN_LTO_SUPPORTED)
        message(FATAL_ERROR
            "SOKOBAN_ENABLE_LTO was requested but is unavailable: ${SOKOBAN_LTO_ERROR}")
    endif()
endif()

# Most first-party compile time is spent parsing the same standard headers.
# One precompiled header per target holds those plus Math.hpp. First-party
# headers that change often - config, tuning, render types - stay out, or
# every edit to them would rebuild the PCH and then everything. clang-tidy
# cannot consume another compiler's PCH, so tidy builds turn this off.
set(SOKOBAN_PRECOMPILED_HEADER_LIST
    <algorithm>
    <array>
    <atomic>
    <chrono>
    <cmath>
    <cstddef>
    <cstdint>
    <cstring>
    <filesystem>
    <functional>
    <map>
    <memory>
    <mutex>
    <optional>
    <span>
    <string>
    <string_view>
    <unordered_map>
    <utility>
    <variant>
    <vector>
    "${CMAKE_CURRENT_SOURCE_DIR}/src/engine/Math.hpp"
)

# Extra arguments add target-specific headers, such as <vulkan/vulkan.h> for
# the targets that talk to Vulkan.
function(sokoban_enable_precompiled_headers target)
    if(NOT SOKOBAN_PRECOMPILED_HEADERS OR SOKOBAN_ENABLE_CLANG_TIDY)
        return()
    endif()
    foreach(header IN LISTS SOKOBAN_PRECOMPILED_HEADER_LIST ARGN)
        target_precompile_headers(${target} PRIVATE
            "$<$<COMPILE_LANGUAGE:CXX>:${header}>")
    endforeach()
endfunction()

function(sokoban_enable_lto target)
    if(SOKOBAN_ENABLE_LTO)
        set_property(TARGET ${target} PROPERTY
            INTERPROCEDURAL_OPTIMIZATION_RELEASE TRUE)
    endif()
endfunction()

if(NOT SOKOBAN_HEADLESS_TESTS_ONLY)
    add_executable(sokoban_content_tool
        tools/ContentTool.cpp
    )
    target_include_directories(sokoban_content_tool PRIVATE src)
    set_target_properties(sokoban_content_tool PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/tools/$<CONFIG>"
    )
    sokoban_enable_warnings(sokoban_content_tool)
    sokoban_enable_lto(sokoban_content_tool)
endif()

add_library(sokoban_meshoptimizer STATIC
    third_party/meshoptimizer/allocator.cpp
    third_party/meshoptimizer/indexgenerator.cpp
    third_party/meshoptimizer/vcacheoptimizer.cpp
    third_party/meshoptimizer/vfetchoptimizer.cpp
    third_party/meshoptimizer/indexanalyzer.cpp
)
target_include_directories(sokoban_meshoptimizer SYSTEM PUBLIC third_party/meshoptimizer)
sokoban_enable_lto(sokoban_meshoptimizer)

# Shared readers, geometry compilation and texture encoding for the runtime and
# offline packager. A gameplay-only edit must not relink the content tool:
# the tool identity invalidates the incremental package when it changes.
add_library(sokoban_content_pipeline STATIC
    src/engine/AnimationCatalog.cpp
    src/engine/AssetManifest.cpp
    src/engine/AssetPublication.cpp
    src/engine/AtomicFile.cpp
    src/engine/BoardGroundGeometry.cpp
    src/engine/BoardLighting.cpp
    src/engine/BoardWater.cpp
    src/engine/BoardZoom.cpp
    src/engine/CampaignMetadata.cpp
    src/engine/ContentInventory.cpp
    src/engine/ContentPackage.cpp
    src/engine/ContentStage.cpp
    src/engine/DemoList.cpp
    src/engine/FileLock.cpp
    src/engine/FrameArena.cpp
    src/engine/GltfContent.cpp
    src/engine/GroundBlendMask.cpp
    src/engine/GroundBodyGeometry.cpp
    src/engine/GroundGeometry.cpp
    src/engine/GroundTileCapLookup.cpp
    src/engine/GroundTileGeometry.cpp
    src/engine/LinkColors.cpp
    src/engine/Localization.cpp
    src/engine/Log.cpp
    src/engine/LogQueue.cpp
    src/engine/MoodLibrary.cpp
    src/engine/OverworldMap.cpp
    src/engine/Profiler.cpp
    src/engine/Puzzle.cpp
    src/engine/PuzzleChecks.cpp
    src/engine/PuzzleRecords.cpp
    src/engine/PuzzleText.cpp
    src/engine/PuzzleUpgrades.cpp
    src/engine/PuzzleCatalog.cpp
    src/engine/PuzzleProjectStore.cpp
    src/engine/TaskSystem.cpp
    src/engine/TextureSource.cpp
    src/engine/TileThumbnailPaths.cpp
    src/engine/TileTypes.cpp
    src/engine/TileVisual.cpp
    src/engine/TileVisualGeometry.cpp
    src/engine/render/CgltfImplementation.cpp
    src/engine/render/CompressedTextureArtifact.cpp
    src/engine/render/GltfMesh.cpp
    src/engine/render/GroundMeshGeometry.cpp
    src/engine/render/GroundRimGeometry.cpp
    src/engine/render/ImageData.cpp
    src/engine/render/PngWriter.cpp
    src/engine/render/ProcessedGroundArtifact.cpp
    src/engine/render/StbImageImplementation.cpp
    src/engine/render/TextureSourceLoader.cpp
)
add_library(sokoban_core STATIC
    src/engine/ActionPlan.cpp
    src/engine/ActionScheduler.cpp
    src/engine/AnimationCatalogEditor.cpp
    src/engine/AnimationEventSequencer.cpp
    src/engine/AnimationPreviewScene.cpp
    src/engine/AsyncSaveStore.cpp
    src/engine/ActionFeedbackEffects.cpp
    src/engine/AssetManifestEditor.cpp
    src/engine/AtmosphericAudio.cpp
    src/engine/AudioSystem.cpp
    src/engine/BeamEffects.cpp
    src/engine/Beams.cpp
    src/engine/CampaignContent.cpp
    src/engine/CampaignSession.cpp
    src/engine/BoardLayout.cpp
    src/engine/BoardSketch.cpp
    src/engine/CrashDiagnostics.cpp
    src/engine/DecorationAssetRegistry.cpp
    src/engine/DemoCampaign.cpp
    src/engine/DemoOpinions.cpp
    src/engine/DetachedCamera.cpp
    src/engine/DevSession.cpp
    src/engine/DecorationGizmo.cpp
    src/engine/DecorationMeshCatalog.cpp
    src/engine/EditorInteraction.cpp
    src/engine/Footfalls.cpp
    src/engine/GameplayAudioMotion.cpp
    src/engine/CombatAudio.cpp
    src/engine/HeroAudio.cpp
    src/engine/MechanismAudio.cpp
    src/engine/PhysicalAudio.cpp
    src/engine/ActionLegs.cpp
    src/engine/GameplayPresentation.cpp
    src/engine/GameplayPresentationCues.cpp
    src/engine/GameplayPresentationEffects.cpp
    src/engine/GameplayPresentationTimeline.cpp
    src/engine/MotionTracks.cpp
    src/engine/MoveScript.cpp
    src/engine/PieceVisibility.cpp
    src/engine/WallDecorations.cpp
    src/engine/GameplayLoop.cpp
    src/engine/GameplaySession.cpp
    src/engine/Input.cpp
    src/engine/InputBindings.cpp
    src/engine/WorldTransition.cpp
    src/engine/OverworldMapEditor.cpp
    src/engine/OverworldSplatTiling.cpp
    src/engine/OverworldView.cpp
    src/engine/EditorParts.cpp
    src/engine/FencePlacement.cpp
    src/engine/PuzzleEditor.cpp
    src/engine/PuzzleEditorDecorations.cpp
    src/engine/PuzzleEditorDocuments.cpp
    src/engine/PuzzleEditorGround.cpp
    src/engine/PuzzleEditorHistory.cpp
    src/engine/PuzzleEditorLinks.cpp
    src/engine/PuzzleEditorMoves.cpp
    src/engine/PuzzleEditorProject.cpp
    src/engine/PuzzleEditorRegions.cpp
    src/engine/PuzzleEditorResize.cpp
    src/engine/PuzzleEditorSelectors.cpp
    src/engine/PuzzleEditorTiles.cpp
    src/engine/MakerAutosaveWriter.cpp
    src/engine/MakerDraftCodec.cpp
    src/engine/MakerDraftStore.cpp
    src/engine/CampaignLibrary.cpp
    src/engine/MakerRecoveryStore.cpp
    src/engine/MakerSession.cpp
    src/engine/MakerSessionAreas.cpp
    src/engine/MakerSessionDrafts.cpp
    src/engine/MakerSessionGroundPaint.cpp
    src/engine/MakerSessionInspection.cpp
    src/engine/MakerSessionLayers.cpp
    src/engine/MakerSessionLinks.cpp
    src/engine/MakerSessionOverworld.cpp
    src/engine/MakerSessionParts.cpp
    src/engine/MakerSessionProblems.cpp
    src/engine/MakerSessionSelectors.cpp
    src/engine/MakerTileGraph.cpp
    src/engine/MakerSessionStrokes.cpp
    src/engine/PuzzleAssetAssociations.cpp
    src/engine/MirrorParticleEffect.cpp
    src/engine/MiniaudioImpl.cpp
    src/engine/ParticleSystem.cpp
    src/engine/AmbientMotes.cpp
    src/engine/EffectLights.cpp
    src/engine/PerformanceAnalysis.cpp
    src/engine/PerformanceSessionRecorder.cpp
    src/engine/GameplayRoute.cpp
    src/engine/SolutionRoute.cpp
    src/engine/TurretParticleEffect.cpp
    src/engine/PresentationSettings.cpp
    src/engine/PlayerProfile.cpp
    src/engine/PresentationTransactionBuilder.cpp
    src/engine/ProcessMemory.cpp
    src/engine/PerformanceFixtures.cpp
    src/engine/RenderFrameBuilder.cpp
    src/engine/CliffWallGeometry.cpp
    src/engine/RenderFrameBuilderEditor.cpp
    src/engine/RenderFrameParts.cpp
    src/engine/render/RenderTypes.cpp
    src/engine/Reservation.cpp
    src/engine/Rules.cpp
    src/engine/RuntimeContent.cpp
    src/engine/SaveSlotManager.cpp
    src/engine/SaveStore.cpp
    src/engine/Solution.cpp
    src/engine/SolutionCoverage.cpp
    src/engine/SolutionPlayback.cpp
    src/engine/SolutionStore.cpp
    src/engine/SourceWatcher.cpp
    src/engine/GraphicsPresets.cpp
    src/engine/SettingsCoordinator.cpp
    src/engine/SettingsTypes.cpp
    src/engine/ShaderHotReload.cpp
    src/engine/SplatBrush.cpp
    src/engine/SplatCanvas.cpp
    src/engine/SplatPainter.cpp
    src/engine/StateDelta.cpp
    src/engine/TileThumbnailBake.cpp
    src/engine/Tuning.cpp
    src/engine/Window.cpp
    src/engine/render/AnimationController.cpp
    src/engine/render/AtmosphereMath.cpp
    src/engine/render/AssetLoadScheduler.cpp
    src/engine/render/DrawInstanceBudget.cpp
    src/engine/render/FrameResourceTracker.cpp
    src/engine/render/FrameTimeTelemetry.cpp
    src/engine/render/GeometrySuballocator.cpp
    src/engine/render/GpuMaterial.cpp
    src/engine/render/GpuSkinning.cpp
    src/engine/render/GroundRimSurfaceCache.cpp
    src/engine/render/GroundChunkGeometry.cpp
    src/engine/render/IndexedMeshOptimization.cpp
    src/engine/render/MaterialRenderPolicy.cpp
    src/engine/render/OpaqueDrawSorter.cpp
    src/engine/render/PbrMaterial.cpp
    src/engine/render/PointShadowFaceCache.cpp
    src/engine/render/RenderAssetRequirements.cpp
    src/engine/render/RenderResolution.cpp
    src/engine/render/RuntimeTextureCatalog.cpp
    src/engine/render/RuntimeTextureCatalogCache.cpp
    src/engine/render/SsaoMath.cpp
    src/engine/render/TextureMipResidency.cpp
    src/engine/render/Tonemap.cpp
    src/engine/render/UploadRingAllocator.cpp
    src/engine/render/RendererReconfiguration.cpp
    src/engine/render/IsoSceneCamera.cpp
    src/engine/render/IsoSceneEffects.cpp
    src/engine/render/IsoScenePicking.cpp
    src/engine/render/IsoScenePreparer.cpp
    src/engine/render/IslandShadow.cpp
    src/engine/render/WeatherLook.cpp
    src/engine/render/BackgroundIslands.cpp
    src/engine/render/BackgroundIslandBake.cpp
)
add_library(Sokoban::core ALIAS sokoban_core)

# Replaces the global allocation operators of whatever executable links it, so
# only the allocation suites and SOKOBAN_TRACK_ALLOCATIONS builds may.
add_library(sokoban_allocation_tracker OBJECT EXCLUDE_FROM_ALL
    src/engine/AllocationTracker.cpp
)
target_include_directories(sokoban_allocation_tracker PUBLIC src)
target_compile_definitions(sokoban_allocation_tracker PUBLIC SOKOBAN_TRACK_ALLOCATIONS=1)
target_compile_features(sokoban_allocation_tracker PUBLIC cxx_std_20)
if(WIN32)
    target_link_libraries(sokoban_allocation_tracker PUBLIC dbghelp)
endif()
target_include_directories(sokoban_content_pipeline PUBLIC src)
target_include_directories(sokoban_core PUBLIC src)
target_include_directories(sokoban_core SYSTEM PRIVATE third_party/miniaudio)
target_link_libraries(sokoban_content_pipeline
    PUBLIC SDL3::SDL3
    PRIVATE Threads::Threads sokoban_json sokoban_stb sokoban_cgltf
        sokoban_bc7enc16
)
target_link_libraries(sokoban_core PUBLIC sokoban_content_pipeline
    PRIVATE Threads::Threads sokoban_json sokoban_stb sokoban_cgltf
        sokoban_meshoptimizer
)
if(WIN32)
    target_link_libraries(sokoban_core PRIVATE dbghelp psapi)
endif()
target_compile_definitions(sokoban_core PRIVATE
    SOKOBAN_GAME_VERSION="${PROJECT_VERSION}"
)

# Defined once, PUBLIC, on the library every other target links. This flag
# decides whether Application and DebugUi declare some of their members, so a
# translation unit that saw a different value would disagree with the rest of
# the program about the size and layout of those classes - an ODR violation
# that links cleanly and misbehaves at runtime. The headers used to guard
# against an undefined flag by quietly defining it to 0 themselves, which is
# what made that failure silent; they now refuse to compile instead, and this
# is the definition that keeps them satisfied.
target_compile_definitions(sokoban_content_pipeline PUBLIC
    "SOKOBAN_ENABLE_DEBUG_UI=$<IF:${SOKOBAN_DEVELOPER_TOOLS_ENABLED},1,0>"
)
if(UNIX AND NOT APPLE)
    # miniaudio dynamically loads native audio backends on Unix-like systems.
    target_link_libraries(sokoban_core PRIVATE ${CMAKE_DL_LIBS} m)
endif()
foreach(library IN ITEMS sokoban_content_pipeline sokoban_core)
    sokoban_enable_warnings(${library})
    sokoban_enable_precompiled_headers(${library})
    sokoban_enable_lto(${library})
endforeach()

if(MSVC)
    add_subdirectory(cmake/profile-codec)
    target_link_libraries(sokoban_core PRIVATE sokoban_profile_codec)
else()
    target_sources(sokoban_core PRIVATE src/engine/PlayerProfileCodec.cpp)
endif()

add_subdirectory(cmake/text)

# Makes, checks, plays and solves boards from a terminal (docs/level-tools.md).
# A library of its own, so that the game cannot have the solver.
add_library(sokoban_level_tools STATIC
    src/engine/BoardDifficulty.cpp
    src/engine/BoardMover.cpp
    src/engine/BoardPositions.cpp
    src/engine/BoardSolver.cpp
    src/engine/LevelTool.cpp
)
target_link_libraries(sokoban_level_tools PUBLIC Sokoban::core)
sokoban_enable_warnings(sokoban_level_tools)
sokoban_enable_lto(sokoban_level_tools)
if(NOT SOKOBAN_HEADLESS_TESTS_ONLY)
    add_executable(sokoban_level_tool tools/LevelTool.cpp)
    target_link_libraries(sokoban_level_tool PRIVATE sokoban_level_tools)
    set_target_properties(sokoban_level_tool PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/tools/$<CONFIG>"
    )
    sokoban_enable_warnings(sokoban_level_tool)
    sokoban_enable_lto(sokoban_level_tool)
    # Plays another game's puzzles with our rules, for tools/sinking_star/sinking_star.py.
    add_executable(sokoban_sinking_star_check tools/sinking_star/SinkingStarCheck.cpp)
    target_link_libraries(sokoban_sinking_star_check PRIVATE Sokoban::core sokoban_json)
    set_target_properties(sokoban_sinking_star_check PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/tools/$<CONFIG>"
    )
    # The search for the moments goes one call deeper with every key, and some solutions have 500.
    target_link_options(sokoban_sinking_star_check PRIVATE "$<$<CXX_COMPILER_ID:MSVC>:/STACK:268435456>")
    sokoban_enable_warnings(sokoban_sinking_star_check)
    sokoban_enable_lto(sokoban_sinking_star_check)
endif()

# Compile filled SVG paths once. The resulting immutable tables are linked
# into the UI, including in headless tests. Python is only used at build time.
find_package(Python3 3.9 COMPONENTS Interpreter REQUIRED)
file(GLOB SOKOBAN_ICON_INPUTS CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/assets/kenney_input-prompts_1.5/*/Vector/*.svg"
    "${CMAKE_CURRENT_SOURCE_DIR}/assets/kenney_input-prompts_1.5/*/*_sheet_default.xml"
    "${CMAKE_CURRENT_SOURCE_DIR}/assets/ui/icons/*.svg")
set(SOKOBAN_ICON_TABLE "${CMAKE_CURRENT_BINARY_DIR}/generated/UiIcons.inc")
add_custom_command(
    OUTPUT "${SOKOBAN_ICON_TABLE}"
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tools/compile_ui_icons.py"
        --assets "${CMAKE_CURRENT_SOURCE_DIR}/assets" --output "${SOKOBAN_ICON_TABLE}"
    DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/tools/compile_ui_icons.py" ${SOKOBAN_ICON_INPUTS}
    COMMENT "Compiling SVG paths for the UI"
    VERBATIM)

add_library(sokoban_ui STATIC
    "${SOKOBAN_ICON_TABLE}"
    src/engine/InputRouter.cpp
    src/engine/MakerController.cpp
    src/engine/MakerControllerCampaigns.cpp
    src/engine/MakerControllerCommands.cpp
    src/engine/MakerControllerDrafts.cpp
    src/engine/MakerControllerEditFrame.cpp
    src/engine/MakerControllerGroundPaint.cpp
    src/engine/MakerControllerMeshDecorations.cpp
    src/engine/MakerControllerMeshViewport.cpp
    src/engine/MakerControllerModals.cpp
    src/engine/MakerControllerOverlays.cpp
    src/engine/MakerControllerParts.cpp
    src/engine/MakerControllerPlaytest.cpp
    src/engine/MakerControllerProblems.cpp
    src/engine/MakerControllerRecovery.cpp
    src/engine/MakerControllerViewport.cpp
    src/engine/ui/MakerMoodDialog.cpp
    src/engine/ui/MakerTileGraphView.cpp
    src/engine/ui/MakerOptions.cpp
    src/engine/ShellFlow.cpp
    src/engine/ui/DemoScreen.cpp
    src/engine/ui/FontAtlas.cpp
    src/engine/ui/TextLayout.cpp
    src/engine/ui/InputPrompts.cpp
    src/engine/ui/MenuKit.cpp
    src/engine/ui/MakerView.cpp
    src/engine/ui/MakerViewDialogs.cpp
    src/engine/ui/MakerViewDrafts.cpp
    src/engine/ui/MakerViewLinks.cpp
    src/engine/ui/MakerViewOverworldMap.cpp
    src/engine/ui/MakerViewPalette.cpp
    src/engine/ui/MakerViewPanels.cpp
    src/engine/ui/MakerViewParts.cpp
    src/engine/ui/MakerViewTimeline.cpp
    src/engine/ui/MakerViewToolbar.cpp
    src/engine/ui/MakerViewVariations.cpp
    src/engine/ui/MakerElevatorPlacement.cpp
    src/engine/ui/OptionsMenu.cpp
    src/engine/ui/OptionsMenuView.cpp
    src/engine/ui/SdlTextInput.cpp
    src/engine/ui/SelectorPrompt.cpp
    src/engine/ui/SvgIcons.cpp
    src/engine/ui/LecternDialog.cpp
    src/engine/ui/TitleScreen.cpp
    src/engine/ui/Ui.cpp
    src/engine/ui/UiColorPicker.cpp
    src/engine/ui/UiControls.cpp
    src/engine/ui/UiDialog.cpp
    src/engine/ui/UiLayout.cpp
    src/engine/ui/UiPropertyInspector.cpp
    src/engine/ui/UiScroll.cpp
    src/engine/ui/UiSearchPicker.cpp
    src/engine/ui/UiTextArea.cpp
    src/engine/ui/UiTextCaret.cpp
    src/engine/ui/UiTextEdit.cpp
    src/engine/ui/UiTextField.cpp
    src/engine/ui/UiTextInput.cpp
)
add_library(Sokoban::ui ALIAS sokoban_ui)
target_include_directories(sokoban_ui PUBLIC src PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/generated")
target_link_libraries(sokoban_ui
    PUBLIC sokoban_core
    PRIVATE sokoban_text_dependencies
)
sokoban_enable_warnings(sokoban_ui)
sokoban_enable_precompiled_headers(sokoban_ui)
sokoban_enable_lto(sokoban_ui)

if(MSVC)
    set_source_files_properties(src/engine/MiniaudioImpl.cpp PROPERTIES COMPILE_OPTIONS /W0)
else()
    set_source_files_properties(src/engine/MiniaudioImpl.cpp PROPERTIES COMPILE_OPTIONS -w)
endif()

# Compile vendor implementations without applying the first-party lint policy
# or injecting the shared PCH into their macro-controlled headers.
set(SOKOBAN_VENDOR_IMPLEMENTATION_SOURCES
    src/engine/MiniaudioImpl.cpp
    src/engine/render/CgltfImplementation.cpp
    src/engine/render/StbImageImplementation.cpp
    src/engine/render/VulkanMemoryAllocatorImplementation.cpp
)
set_source_files_properties(${SOKOBAN_VENDOR_IMPLEMENTATION_SOURCES}
    ${SOKOBAN_IMGUI_SOURCES}
    PROPERTIES SKIP_LINTING ON SKIP_PRECOMPILE_HEADERS ON)

if(NOT SOKOBAN_HEADLESS_TESTS_ONLY)
add_library(sokoban_render_vulkan STATIC
    src/engine/render/VulkanRenderer.cpp
    src/engine/render/VulkanRendererDebugUi.cpp
    src/engine/render/VulkanRendererPicking.cpp
    src/engine/render/VulkanRendererStats.cpp
    src/engine/render/VulkanDeviceContext.cpp
    src/engine/render/VulkanDebugUtils.cpp
    src/engine/render/VulkanDiagnostics.cpp
    src/engine/render/VulkanDeviceSelection.cpp
    src/engine/render/VulkanGpuProfiler.cpp
    src/engine/render/VulkanGeometryArena.cpp
    src/engine/render/VulkanGroundChunkCache.cpp
    src/engine/render/VulkanMemoryAllocator.cpp
    src/engine/render/VulkanMemoryAllocatorImplementation.cpp
    src/engine/render/VulkanModelResources.cpp
    src/engine/render/VulkanOcclusionQueries.cpp
    src/engine/render/VulkanTextureUploader.cpp
    src/engine/render/VulkanUploadRing.cpp
    src/engine/render/VulkanPipelineCache.cpp
    src/engine/render/VulkanPipelineFactory.cpp
    src/engine/render/VulkanResourceUtils.cpp
    src/engine/render/VulkanPostTargets.cpp
    src/engine/render/VulkanSceneRecorder.cpp
    src/engine/render/SceneRecordingSession.cpp
    src/engine/render/SceneRecordingAtmosphere.cpp
    src/engine/render/SceneRecordingBackground.cpp
    src/engine/render/SceneRecordingFaces.cpp
    src/engine/render/SceneRecordingFullscreen.cpp
    src/engine/render/SceneRecordingGround.cpp
    src/engine/render/SceneRecordingModels.cpp
    src/engine/render/SceneRecordingOutlines.cpp
    src/engine/render/SceneRecordingShadows.cpp
    src/engine/render/SceneRecordingUi.cpp
    src/engine/render/SceneRecordingWeather.cpp
    src/engine/render/VulkanSceneDescriptors.cpp
    src/engine/render/VulkanWaterCellCache.cpp
    src/engine/render/VulkanWeatherResources.cpp
    src/engine/render/VulkanShadowPass.cpp
    src/engine/render/VulkanFrameCapture.cpp
    src/engine/render/VulkanThumbnailPass.cpp
    src/engine/render/VulkanSwapchainResources.cpp
    src/engine/render/VulkanUiResources.cpp
)
add_library(Sokoban::render_vulkan ALIAS sokoban_render_vulkan)
if(SOKOBAN_ENABLE_DEVELOPER_TOOLS)
    # The workspace, and the windows whose tests draw them without a GPU. This
    # library already owns ImGui; player builds omit them all.
    target_sources(sokoban_render_vulkan PRIVATE
        "$<${SOKOBAN_DEVELOPER_TOOLS_ENABLED}:src/engine/DebugUi.cpp>"
        "$<${SOKOBAN_DEVELOPER_TOOLS_ENABLED}:src/engine/DebugUiThemes.cpp>"
        "$<${SOKOBAN_DEVELOPER_TOOLS_ENABLED}:src/engine/LogDebugUi.cpp>"
        "$<${SOKOBAN_DEVELOPER_TOOLS_ENABLED}:src/engine/ProfilerDebugUi.cpp>"
        "$<${SOKOBAN_DEVELOPER_TOOLS_ENABLED}:src/engine/PuzzleEditorDebugUi.cpp>"
        "$<${SOKOBAN_DEVELOPER_TOOLS_ENABLED}:src/engine/PuzzleEditorDebugUiDecorations.cpp>"
        "$<${SOKOBAN_DEVELOPER_TOOLS_ENABLED}:src/engine/PuzzleEditorDebugUiDevices.cpp>"
        "$<${SOKOBAN_DEVELOPER_TOOLS_ENABLED}:src/engine/PuzzleEditorDebugUiFiles.cpp>"
        "$<${SOKOBAN_DEVELOPER_TOOLS_ENABLED}:src/engine/PuzzleEditorDebugUiGround.cpp>"
        "$<${SOKOBAN_DEVELOPER_TOOLS_ENABLED}:src/engine/PuzzleEditorDebugUiLighting.cpp>"
        "$<${SOKOBAN_DEVELOPER_TOOLS_ENABLED}:src/engine/PuzzleEditorDebugUiTiles.cpp>"
        "$<${SOKOBAN_DEVELOPER_TOOLS_ENABLED}:src/engine/DemoListDebugUi.cpp>"
        "$<${SOKOBAN_DEVELOPER_TOOLS_ENABLED}:src/engine/SolutionRouteDebugUi.cpp>"
        "$<${SOKOBAN_DEVELOPER_TOOLS_ENABLED}:src/engine/TuningDebugUi.cpp>")
    foreach(imgui_source IN LISTS SOKOBAN_IMGUI_SOURCES)
        target_sources(sokoban_render_vulkan PRIVATE
            "$<${SOKOBAN_DEVELOPER_TOOLS_ENABLED}:${imgui_source}>")
    endforeach()
endif()
target_include_directories(sokoban_render_vulkan PUBLIC src)
target_include_directories(sokoban_render_vulkan SYSTEM PRIVATE
        third_party/imgui
        third_party/imgui/backends
        third_party/imgui/misc/cpp
)
target_include_directories(sokoban_render_vulkan SYSTEM PRIVATE third_party/vma)
target_link_libraries(sokoban_render_vulkan
    PUBLIC
        sokoban_core
        sokoban_ui
        Vulkan::Vulkan
        SDL3::SDL3
)
target_compile_definitions(sokoban_render_vulkan PRIVATE
    SOKOBAN_ENABLE_VALIDATION=$<IF:$<AND:$<CONFIG:Debug>,$<BOOL:${SOKOBAN_ENABLE_VALIDATION}>>,1,0>
)
sokoban_enable_warnings(sokoban_render_vulkan)
sokoban_enable_precompiled_headers(sokoban_render_vulkan <vulkan/vulkan.h>)
sokoban_enable_lto(sokoban_render_vulkan)

# VMA is a vendored single-header implementation. Keep third-party diagnostics
# out of the project's warning budget while retaining warnings for the wrapper.
if(MSVC)
    set_source_files_properties(
        src/engine/render/VulkanMemoryAllocatorImplementation.cpp
        PROPERTIES COMPILE_OPTIONS "/w")
else()
    set_source_files_properties(
        src/engine/render/VulkanMemoryAllocatorImplementation.cpp
        PROPERTIES COMPILE_OPTIONS "-w")
endif()

target_link_libraries(sokoban_content_tool PRIVATE sokoban_content_pipeline)
if(WIN32 AND MSVC)
    target_sources(sokoban_content_tool PRIVATE resources/WindowsLongPaths.manifest)
endif()

set(SOKOBAN_APPLICATION_SOURCES
    src/main.cpp
    src/engine/Application.cpp
    src/engine/ApplicationCampaign.cpp
    src/engine/ApplicationBoardPictures.cpp
    src/engine/ApplicationDemo.cpp
    src/engine/ApplicationEvidence.cpp
    src/engine/ApplicationFrames.cpp
    src/engine/ApplicationMakerHost.cpp
    src/engine/ApplicationPerformance.cpp
    src/engine/ApplicationRoute.cpp
    src/engine/ApplicationSolutionRoute.cpp
    src/engine/ApplicationStartup.cpp
    src/engine/ApplicationUi.cpp
    src/engine/DemoMode.cpp
)
if(SOKOBAN_ENABLE_DEVELOPER_TOOLS)
    list(APPEND SOKOBAN_APPLICATION_SOURCES
        "$<${SOKOBAN_DEVELOPER_TOOLS_ENABLED}:src/engine/AnimationCatalogDebugUi.cpp>"
        "$<${SOKOBAN_DEVELOPER_TOOLS_ENABLED}:src/engine/AnimationPreviewDebugUi.cpp>"
        "$<${SOKOBAN_DEVELOPER_TOOLS_ENABLED}:src/engine/ApplicationAuthoring.cpp>"
        "$<${SOKOBAN_DEVELOPER_TOOLS_ENABLED}:src/engine/ApplicationTools.cpp>"
        "$<${SOKOBAN_DEVELOPER_TOOLS_ENABLED}:src/engine/ApplicationToolsBoard.cpp>"
        "$<${SOKOBAN_DEVELOPER_TOOLS_ENABLED}:src/engine/ApplicationToolsGround.cpp>"
        "$<${SOKOBAN_DEVELOPER_TOOLS_ENABLED}:src/engine/ApplicationDebugUi.cpp>"
        "$<${SOKOBAN_DEVELOPER_TOOLS_ENABLED}:src/engine/AssetManifestDebugUi.cpp>"
        "$<${SOKOBAN_DEVELOPER_TOOLS_ENABLED}:src/engine/RenderStatsDebugUi.cpp>"
        "$<${SOKOBAN_DEVELOPER_TOOLS_ENABLED}:src/engine/ShaderReloadPanel.cpp>"
        "$<${SOKOBAN_DEVELOPER_TOOLS_ENABLED}:src/engine/SolutionStoreQueue.cpp>"
    )
endif()
# Staging is required before the executable target is ready to launch. Its
# C++ files and PCH can compile while the tool and the assets are built.
add_library(sokoban_application OBJECT ${SOKOBAN_APPLICATION_SOURCES})
add_executable(sokoban)
target_link_libraries(sokoban PRIVATE sokoban_application)

option(SOKOBAN_TRACK_ALLOCATIONS
    "Record the call stack of every heap allocation the game makes while a frame runs" OFF)
if(SOKOBAN_TRACK_ALLOCATIONS)
    target_link_libraries(sokoban_application PRIVATE sokoban_allocation_tracker)
    target_link_libraries(sokoban PRIVATE sokoban_allocation_tracker)
endif()

if(WIN32)
    # Keep Explorer properties, the executable icon, and high-DPI behavior in
    # the binary instead of relying on developer-machine shortcuts.
    set(SOKOBAN_PRODUCT_NAME "Sokoban 3D")
    set(SOKOBAN_COPYRIGHT_YEAR "2026")
    set(SOKOBAN_WINDOWS_VERSION_COMMAS
        "${PROJECT_VERSION_MAJOR},${PROJECT_VERSION_MINOR},${PROJECT_VERSION_PATCH},0")
    set(SOKOBAN_ICON_RESOURCE
        "${CMAKE_CURRENT_SOURCE_DIR}/resources/Sokoban.ico")
    set(SOKOBAN_MANIFEST_RESOURCE
        "${CMAKE_CURRENT_SOURCE_DIR}/resources/Sokoban.manifest")
    if(NOT EXISTS "${SOKOBAN_ICON_RESOURCE}")
        message(FATAL_ERROR
            "Missing ${SOKOBAN_ICON_RESOURCE}. Run tools/GenerateWindowsIcon.ps1 first.")
    endif()
    file(TO_CMAKE_PATH "${SOKOBAN_ICON_RESOURCE}" SOKOBAN_ICON_RESOURCE)
    file(TO_CMAKE_PATH "${SOKOBAN_MANIFEST_RESOURCE}" SOKOBAN_MANIFEST_RESOURCE)
    file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/generated")
    set(SOKOBAN_WINDOWS_RESOURCE_FILE
        "${CMAKE_CURRENT_BINARY_DIR}/generated/SokobanVersion.rc")
    configure_file(
        "${CMAKE_CURRENT_SOURCE_DIR}/resources/SokobanVersion.rc.in"
        "${SOKOBAN_WINDOWS_RESOURCE_FILE}"
        @ONLY
    )
    target_sources(sokoban PRIVATE "${SOKOBAN_WINDOWS_RESOURCE_FILE}")
    # MSVC already owns manifest resource 1, so the application manifest is
    # merged into it rather than defined a second time in .rc. Listing it as a
    # source lets CMake do that merge for every generator: the Visual Studio
    # generators hand it to MSBuild's manifest tool, and Ninja/Makefiles merge
    # it with mt.exe after linking. Passing /MANIFESTINPUT to the linker
    # directly only worked under MSBuild, which also adds /MANIFEST:EMBED;
    # under Ninja the link failed with LNK1220.
    target_sources(sokoban PRIVATE "${SOKOBAN_MANIFEST_RESOURCE}")
endif()

set_target_properties(sokoban PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/$<CONFIG>"
)

# Only the manifest, glTF documents and campaign can determine the complete
# inventory. Check readiness on every game build and reuse compressed textures
# by source bytes whenever a development package needs restaging.
set(SOKOBAN_CONTENT_STAGE_OPTIONS)
set(SOKOBAN_CONTENT_STAGE_COMMAND "$<TARGET_FILE:sokoban_content_tool>")
if(SOKOBAN_INCREMENTAL_CONTENT)
    # The developer wrapper checks the saved dependency inventory before
    # launching the native validator. Shipping always runs the tool directly.
    find_package(Python3 3.11 COMPONENTS Interpreter QUIET)
    if(Python3_Interpreter_FOUND)
        list(PREPEND SOKOBAN_CONTENT_STAGE_COMMAND
            "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tools/stage_dev_content.py")
    endif()
    list(APPEND SOKOBAN_CONTENT_STAGE_OPTIONS
        --incremental
        # Per configuration: floating-point code generation differs between
        # optimization levels, so Debug and Release tools can encode the same
        # image to slightly different (equally valid) blocks. Keeping their
        # caches apart keeps each configuration's package its own.
        --texture-cache "${CMAKE_CURRENT_BINARY_DIR}/content-cache/$<CONFIG>"
    )
endif()
set(SOKOBAN_STAGED_CAMPAIGN_DIR "${CAMPAIGN_SOURCE_DIR}")
set(SOKOBAN_MAKE_CAMPAIGN_COMMAND)
if(SOKOBAN_DEMO_BUILD)
    # The levels are the Maker's, as they are saved on this computer now.
    set(SOKOBAN_STAGED_CAMPAIGN_DIR "${CMAKE_CURRENT_BINARY_DIR}/demo-campaign")
    set(SOKOBAN_MAKE_CAMPAIGN_COMMAND
        COMMAND "$<TARGET_FILE:sokoban_level_tool>" demo
            "${CMAKE_CURRENT_SOURCE_DIR}/demo/demo.json" "${SOKOBAN_STAGED_CAMPAIGN_DIR}")
    # Demos are made often, so textures are kept from one to the next.
    set(SOKOBAN_CONTENT_STAGE_OPTIONS
        --play-only
        --incremental
        --texture-cache "${CMAKE_CURRENT_BINARY_DIR}/content-cache/$<CONFIG>"
    )
endif()
add_custom_target(sokoban_content ALL
    ${SOKOBAN_MAKE_CAMPAIGN_COMMAND}
    COMMAND ${SOKOBAN_CONTENT_STAGE_COMMAND}
        --assets "${CMAKE_CURRENT_SOURCE_DIR}/assets"
        --campaign "${SOKOBAN_STAGED_CAMPAIGN_DIR}"
        --shaders "${SHADER_OUTPUT_DIR}"
        --output "${CMAKE_CURRENT_BINARY_DIR}/$<CONFIG>/assets"
        --version "${PROJECT_VERSION}"
        ${SOKOBAN_CONTENT_STAGE_OPTIONS}
    DEPENDS
        sokoban_content_tool
        sokoban_shaders
    VERBATIM
)
add_dependencies(sokoban sokoban_content)
if(SOKOBAN_DEMO_BUILD)
    add_dependencies(sokoban_content sokoban_level_tool)
    set_target_properties(sokoban PROPERTIES OUTPUT_NAME "Sokoban 3D Demo")
endif()

target_include_directories(sokoban_application PRIVATE
    src
    "${CMAKE_CURRENT_BINARY_DIR}/generated"
)
target_include_directories(sokoban_application SYSTEM PRIVATE
    third_party/imgui
    third_party/imgui/backends
    third_party/imgui/misc/cpp
)
target_link_libraries(sokoban_application PUBLIC
    sokoban_core
    sokoban_ui
    sokoban_render_vulkan
    PRIVATE sokoban_json
)

# Provenance for locally recorded gameplay. These values describe configure
# time explicitly; source exports without .git keep an honest unknown value.
set(SOKOBAN_PROFILE_REVISION "unknown")
set(SOKOBAN_PROFILE_DIRTY "unknown")
find_package(Git QUIET)
if(Git_FOUND)
    execute_process(COMMAND "${GIT_EXECUTABLE}" rev-parse HEAD
        WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
        OUTPUT_VARIABLE _profile_revision OUTPUT_STRIP_TRAILING_WHITESPACE
        ERROR_QUIET RESULT_VARIABLE _profile_git_result)
    if(_profile_git_result EQUAL 0)
        set(SOKOBAN_PROFILE_REVISION "${_profile_revision}")
        execute_process(COMMAND "${GIT_EXECUTABLE}" status --porcelain --untracked-files=no
            WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
            OUTPUT_VARIABLE _profile_dirty OUTPUT_STRIP_TRAILING_WHITESPACE
            ERROR_QUIET RESULT_VARIABLE _profile_git_result)
        if(_profile_git_result EQUAL 0)
            if(_profile_dirty STREQUAL "")
                set(SOKOBAN_PROFILE_DIRTY "false")
            else()
                set(SOKOBAN_PROFILE_DIRTY "true")
            endif()
        endif()
    endif()
endif()

file(GENERATE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/generated/$<CONFIG>/BuildProvenance.hpp"
    CONTENT "#pragma once
#define SOKOBAN_PROFILE_REVISION \"${SOKOBAN_PROFILE_REVISION}\"
#define SOKOBAN_PROFILE_DIRTY \"${SOKOBAN_PROFILE_DIRTY}\"
#define SOKOBAN_PROFILE_CONFIG \"$<CONFIG>\"
#define SOKOBAN_PROFILE_COMPILER \"${CMAKE_CXX_COMPILER_ID}-${CMAKE_CXX_COMPILER_VERSION}\"
#define SOKOBAN_PROFILE_SANITIZERS $<BOOL:${SOKOBAN_ENABLE_SANITIZERS}>
")
target_include_directories(sokoban_application PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/generated/$<CONFIG>")
target_compile_definitions(sokoban_application PRIVATE
    SDL_MAIN_USE_CALLBACKS=0
    SOKOBAN_GAME_VERSION="${PROJECT_VERSION}"
    "$<${SOKOBAN_DEVELOPER_TOOLS_ENABLED}:SOKOBAN_SOURCE_CAMPAIGN_DIR=\"${CAMPAIGN_SOURCE_DIR}\">"
    "$<${SOKOBAN_DEVELOPER_TOOLS_ENABLED}:SOKOBAN_SOURCE_ASSET_DIR=\"${CMAKE_CURRENT_SOURCE_DIR}/assets\">"
    "$<${SOKOBAN_DEVELOPER_TOOLS_ENABLED}:SOKOBAN_SOURCE_ROOT_DIR=\"${CMAKE_CURRENT_SOURCE_DIR}\">"
)

if(MSVC AND SOKOBAN_INSTALL_EXTERNAL_SYMBOLS)
    target_link_options(sokoban PRIVATE "$<$<CONFIG:Release>:/DEBUG:FULL>")
endif()

sokoban_enable_warnings(sokoban_application)
sokoban_enable_precompiled_headers(sokoban_application <vulkan/vulkan.h>)
sokoban_enable_lto(sokoban_application)
sokoban_enable_warnings(sokoban)
sokoban_enable_lto(sokoban)

set(SOKOBAN_RUNTIME_SIGN_TARGET sokoban)
if(WIN32 AND SOKOBAN_SIGN_ARTIFACTS)
    if("${SOKOBAN_SIGNING_CERTIFICATE_THUMBPRINT}" STREQUAL "")
        message(FATAL_ERROR
            "SOKOBAN_SIGN_ARTIFACTS requires SOKOBAN_SIGNING_CERTIFICATE_THUMBPRINT. "
            "Set it from the signing environment; do not commit a certificate identity.")
    endif()
    find_program(SOKOBAN_SIGNTOOL_EXECUTABLE NAMES signtool.exe signtool
        HINTS "$ENV{WindowsSdkDir}/bin/x64")
    if(NOT SOKOBAN_SIGNTOOL_EXECUTABLE)
        file(GLOB SOKOBAN_SIGNTOOL_CANDIDATES
            "C:/Program Files (x86)/Windows Kits/10/bin/*/x64/signtool.exe")
        list(SORT SOKOBAN_SIGNTOOL_CANDIDATES ORDER DESCENDING)
        if(SOKOBAN_SIGNTOOL_CANDIDATES)
            list(GET SOKOBAN_SIGNTOOL_CANDIDATES 0 SOKOBAN_SIGNTOOL_EXECUTABLE)
        endif()
    endif()
    if(NOT SOKOBAN_SIGNTOOL_EXECUTABLE OR NOT EXISTS "${SOKOBAN_SIGNTOOL_EXECUTABLE}")
        message(FATAL_ERROR
            "SOKOBAN_SIGN_ARTIFACTS requires signtool.exe from the Windows SDK")
    endif()
    add_custom_target(sokoban_sign_runtime
        COMMAND "${CMAKE_COMMAND}"
            "-DSIGNTOOL:FILEPATH=${SOKOBAN_SIGNTOOL_EXECUTABLE}"
            "-DARTIFACT:FILEPATH=$<TARGET_FILE:sokoban>"
            "-DTHUMBPRINT:STRING=${SOKOBAN_SIGNING_CERTIFICATE_THUMBPRINT}"
            "-DTIMESTAMP_URL:STRING=${SOKOBAN_SIGNING_TIMESTAMP_URL}"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/SignWindowsArtifact.cmake"
        DEPENDS sokoban
        VERBATIM
    )
    set(SOKOBAN_RUNTIME_SIGN_TARGET sokoban_sign_runtime)
endif()
endif()

# Declares one headless test suite and registers it with CTest.
#   sokoban_add_test(
#       NAME <ctest name>
#       SOURCES <files...>
#       [LIBS <libraries...>]
#       [DEFINITIONS <compile definitions...>]  # for this suite's sources only
#       [DEPENDS <targets...>]                  # built before the suite
#       [ASSET_DIR]   # compiles with SOKOBAN_TEST_ASSET_DIR = source assets
#       [ASSETS_ENV]  # runs with SOKOBAN_ASSETS env var = source assets
#       [STANDALONE TARGET <executable name>]
#   )
#
# Suites share runner executables rather than each being its own program:
# sokoban_vulkan_tests for suites that link sokoban_render_vulkan, and
# sokoban_tests for the rest. With one executable per suite, every change to
# sokoban_core relinked 76 test programs (3.7 GB of Debug PDBs on Windows);
# now it relinks the runners. CTest still sees one test per suite, with the
# same name, so -R, labels, timeouts, and per-suite environments are
# unchanged: each test runs `<runner> <name> [args...]` in its own process.
#
# Each suite keeps its own `int main()` and still reads as a normal program.
# Its sources are compiled with main defined to sokobanTestSuite_<name>, and
# the runner (tests/TestRunner.cpp) dispatches to that function by name. The
# runner's suite table is generated from these declarations, including
# whether each main takes (argc, argv).
#
# STANDALONE keeps a suite in its own executable. Use it only when the suite
# changes something program-wide, such as replacing global operator new, that
# must not leak into other suites.
#
# SOKOBAN_TEST_RUNNERS=OFF gives every suite its own executable again, named
# sokoban_<name>_tests. It defaults to OFF in Clang and GCC sanitizer builds:
# GNU ld needs far more memory for an ASan/UBSan runner than for the game
# (2.7-3.7 GB for each third of sokoban_tests, and more than the 6 GB
# available for all of it, against 0.7 GB for sokoban) because instrumented
# globals multiply the sections it has to order. Separate links keep that job
# within an ordinary CI runner, and sanitizer builds are not an inner loop.
# That measurement is of GNU ld, so an MSVC sanitizer build keeps the runners.
if(SOKOBAN_ENABLE_SANITIZERS AND NOT MSVC)
    set(SOKOBAN_TEST_RUNNERS_DEFAULT OFF)
else()
    set(SOKOBAN_TEST_RUNNERS_DEFAULT ON)
endif()
option(SOKOBAN_TEST_RUNNERS
    "Link test suites into shared runner executables instead of one each"
    ${SOKOBAN_TEST_RUNNERS_DEFAULT})

function(sokoban_add_test)
    cmake_parse_arguments(ARG "ASSET_DIR;ASSETS_ENV;STANDALONE" "NAME;TARGET"
        "SOURCES;LIBS;DEFINITIONS;DEPENDS" ${ARGN})
    if(NOT ARG_NAME OR NOT ARG_SOURCES)
        message(FATAL_ERROR "sokoban_add_test requires NAME and SOURCES")
    endif()
    if(NOT ARG_NAME MATCHES "^[a-z][a-z0-9_]*$")
        message(FATAL_ERROR
            "Test name ${ARG_NAME} must be a lowercase identifier; it also "
            "names the suite's entry point")
    endif()
    if(ARG_STANDALONE AND NOT ARG_TARGET)
        message(FATAL_ERROR "STANDALONE test ${ARG_NAME} requires TARGET")
    elseif(ARG_TARGET AND NOT ARG_STANDALONE)
        message(FATAL_ERROR
            "Test ${ARG_NAME} names TARGET without STANDALONE; runner suites "
            "have no executable of their own")
    endif()
    foreach(test_source IN LISTS ARG_SOURCES)
        if(test_source MATCHES "(^|[/\\\\])src[/\\\\]")
            message(FATAL_ERROR
                "Test ${ARG_NAME} compiles production source ${test_source}; "
                "link its owning Sokoban library instead")
        endif()
    endforeach()

    set(definitions ${ARG_DEFINITIONS})
    if(ARG_ASSET_DIR)
        list(APPEND definitions
            SOKOBAN_TEST_ASSET_DIR="${CMAKE_CURRENT_SOURCE_DIR}/assets")
    endif()

    if(ARG_STANDALONE OR NOT SOKOBAN_TEST_RUNNERS)
        if(ARG_TARGET)
            set(target ${ARG_TARGET})
        else()
            set(target sokoban_${ARG_NAME}_tests)
        endif()
        add_executable(${target} ${ARG_SOURCES})
        target_include_directories(${target} PRIVATE src)
        target_compile_definitions(${target} PRIVATE ${definitions})
        sokoban_enable_warnings(${target})
        add_test(NAME ${ARG_NAME} COMMAND ${target})
    else()
        if(sokoban_render_vulkan IN_LIST ARG_LIBS)
            set(target sokoban_vulkan_tests)
        else()
            set(target sokoban_tests)
        endif()
        if(NOT TARGET ${target})
            add_executable(${target} tests/TestRunner.cpp)
            target_include_directories(${target} PRIVATE
                src
                "${CMAKE_CURRENT_BINARY_DIR}/generated/tests/${target}")
            target_link_libraries(${target} PRIVATE sokoban_ui)
            sokoban_enable_warnings(${target})
            # No PCH here: every suite renames `main` with a per-file macro,
            # and GCC refuses a PCH whose headers mention a macro defined
            # differently on the command line.
            set_property(GLOBAL APPEND PROPERTY SOKOBAN_TEST_RUNNERS ${target})
        endif()
        target_sources(${target} PRIVATE ${ARG_SOURCES})
        set_property(SOURCE ${ARG_SOURCES} APPEND PROPERTY COMPILE_DEFINITIONS
            main=sokobanTestSuite_${ARG_NAME} ${definitions})

        # The runner's table needs to know how to call this suite's main. This
        # is read at configure time: changing a suite between main() and
        # main(argc, argv) needs a reconfigure, or the runner fails to link
        # with an undefined sokobanTestSuite_<name>.
        set(arity "")
        foreach(test_source IN LISTS ARG_SOURCES)
            file(READ "${CMAKE_CURRENT_SOURCE_DIR}/${test_source}" text)
            if(text MATCHES "\nint main\\(\\)")
                set(arity NO_ARGS)
            elseif(text MATCHES "\nint main\\(int [A-Za-z_]+, char\\*\\* [A-Za-z_]+\\)")
                set(arity WITH_ARGS)
            endif()
        endforeach()
        if(NOT arity)
            message(FATAL_ERROR
                "Test ${ARG_NAME}: none of its sources defines `int main()` or "
                "`int main(int argc, char** argv)` at the start of a line")
        endif()
        set_property(GLOBAL APPEND PROPERTY SOKOBAN_TEST_SUITES_${target}
            "SOKOBAN_TEST_SUITE_${arity}(${ARG_NAME})")
        add_test(NAME ${ARG_NAME} COMMAND ${target} ${ARG_NAME})
    endif()

    if(ARG_LIBS)
        target_link_libraries(${target} PRIVATE ${ARG_LIBS})
    endif()
    if(ARG_DEPENDS)
        add_dependencies(${target} ${ARG_DEPENDS})
    endif()
    if(ARG_ASSETS_ENV)
        set_tests_properties(${ARG_NAME} PROPERTIES
            ENVIRONMENT "SOKOBAN_ASSETS=${CMAKE_CURRENT_SOURCE_DIR}/assets")
    endif()
endfunction()

# Writes each runner's suite table once every suite has been declared.
function(sokoban_finalize_test_runners)
    get_property(runners GLOBAL PROPERTY SOKOBAN_TEST_RUNNERS)
    foreach(runner IN LISTS runners)
        get_property(suites GLOBAL PROPERTY SOKOBAN_TEST_SUITES_${runner})
        list(JOIN suites "\n" table)
        file(CONFIGURE
            OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/generated/tests/${runner}/TestSuites.inc"
            CONTENT "// Generated by sokoban_add_test in CMakeLists.txt.\n${table}\n"
            @ONLY)
    endforeach()
endfunction()

if(SOKOBAN_BUILD_TESTS)
    target_compile_definitions(sokoban_core PRIVATE SOKOBAN_ENABLE_TEST_HOOKS=1)
    target_compile_definitions(sokoban_content_pipeline PRIVATE SOKOBAN_ENABLE_TEST_HOOKS=1)
    enable_testing()

    # Fixture regressions join ordinary CTest runs when the local Python
    # environment is ready. Required CI installs the dependencies explicitly
    # and also audits the current assets outside the C++ build matrix.
    find_package(Python3 3.11 COMPONENTS Interpreter QUIET)
    if(Python3_Interpreter_FOUND)
        execute_process(
            COMMAND "${Python3_EXECUTABLE}"
                "${CMAKE_CURRENT_SOURCE_DIR}/tools/run_python_tests.py"
                --check-dependencies
            WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
            RESULT_VARIABLE python_test_dependencies_result
            OUTPUT_VARIABLE python_test_dependencies_output
            ERROR_VARIABLE python_test_dependencies_error
            TIMEOUT 30
        )
        if(python_test_dependencies_result EQUAL 0)
            add_test(NAME python_regressions
                COMMAND "${Python3_EXECUTABLE}"
                    "${CMAKE_CURRENT_SOURCE_DIR}/tools/run_python_tests.py")
            set_tests_properties(python_regressions PROPERTIES
                LABELS "python;tools;assets"
                WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
                ENVIRONMENT "PYTHONDONTWRITEBYTECODE=1"
                TIMEOUT 120)
        else()
            string(STRIP
                "${python_test_dependencies_output}\n${python_test_dependencies_error}"
                python_test_dependencies_message)
            message(WARNING
                "Python regression tests are not registered: ${python_test_dependencies_message}\n"
                "Install with ${Python3_EXECUTABLE} -m pip install -r "
                "${CMAKE_CURRENT_SOURCE_DIR}/tools/requirements-python-tests.txt, then reconfigure.")
        endif()
    else()
        message(WARNING
            "Python regression tests are not registered: Python 3.11 or newer was not found. "
            "Install Python and tools/requirements-python-tests.txt, then reconfigure. "
            "C++ tests remain available.")
    endif()

    # Hardware timings are deliberately not registered with CTest: absolute
    # performance is machine and power-state dependent. The executable emits
    # structured results, a ranked report, and a Chrome/Perfetto CPU trace;
    # the custom target is a convenient quick local run.
    add_executable(sokoban_performance_tests
        tests/PerformanceSuite.cpp
    )
    target_include_directories(sokoban_performance_tests PRIVATE src)
    target_compile_definitions(sokoban_performance_tests PRIVATE
        SOKOBAN_PERFORMANCE_ASSET_DIR="${CMAKE_CURRENT_SOURCE_DIR}/assets"
        SOKOBAN_PERFORMANCE_CAMPAIGN_DIR="${CAMPAIGN_SOURCE_DIR}")
    target_link_libraries(sokoban_performance_tests PRIVATE sokoban_core)
    sokoban_enable_warnings(sokoban_performance_tests)
    sokoban_enable_precompiled_headers(sokoban_performance_tests)
    sokoban_enable_lto(sokoban_performance_tests)
    add_custom_target(performance
        COMMAND $<TARGET_FILE:sokoban_performance_tests>
            --quick
            --output "${CMAKE_CURRENT_BINARY_DIR}/performance-results/$<CONFIG>"
        DEPENDS sokoban_performance_tests
        USES_TERMINAL
        VERBATIM
    )

    if(SOKOBAN_BUILD_VULKAN_SMOKE_TESTS)
        target_compile_definitions(sokoban_render_vulkan PRIVATE
            SOKOBAN_ENABLE_TEST_HOOKS=1)
        sokoban_add_test(NAME vulkan_smoke
            LIBS sokoban_render_vulkan
            SOURCES tests/VulkanSmokeTests.cpp
            DEFINITIONS
                SOKOBAN_ENABLE_TEST_HOOKS=1
                SOKOBAN_TEST_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}"
                SOKOBAN_GAME_VERSION="${PROJECT_VERSION}"
                SOKOBAN_VULKAN_TEST_ASSETS="$<TARGET_FILE_DIR:sokoban>/assets"
            DEPENDS sokoban_content
        )
        set_tests_properties(vulkan_smoke PROPERTIES
            LABELS "vulkan;smoke"
            TIMEOUT 30
            SKIP_RETURN_CODE 77
        )
        if(SOKOBAN_TEST_RUNNERS)
            add_test(NAME sky_clouds COMMAND sokoban_vulkan_tests vulkan_smoke --sky-clouds)
            add_test(NAME ground_debris COMMAND sokoban_vulkan_tests vulkan_smoke --ground-debris)
            add_test(NAME vulkan_geometry_arena COMMAND
                sokoban_vulkan_tests vulkan_smoke --geometry-arena)
            add_test(NAME renderer_frame_ownership COMMAND
                sokoban_vulkan_tests vulkan_smoke --renderer-frame-ownership)
            add_test(NAME asset_streaming COMMAND
                sokoban_vulkan_tests vulkan_smoke --asset-streaming)
        else()
            add_test(NAME sky_clouds COMMAND sokoban_vulkan_smoke_tests --sky-clouds)
            add_test(NAME ground_debris COMMAND sokoban_vulkan_smoke_tests --ground-debris)
            add_test(NAME vulkan_geometry_arena COMMAND
                sokoban_vulkan_smoke_tests --geometry-arena)
            add_test(NAME renderer_frame_ownership COMMAND
                sokoban_vulkan_smoke_tests --renderer-frame-ownership)
            add_test(NAME asset_streaming COMMAND
                sokoban_vulkan_smoke_tests --asset-streaming)
        endif()
        set_tests_properties(vulkan_geometry_arena PROPERTIES
            LABELS "vulkan;memory"
            TIMEOUT 30
            SKIP_RETURN_CODE 77
        )
        set_tests_properties(renderer_frame_ownership PROPERTIES
            LABELS "vulkan;render"
            TIMEOUT 60
            SKIP_RETURN_CODE 77
        )
        # Decodes the whole ground module kit twice, so it stays out of
        # vulkan_smoke's 30 seconds.
        set_tests_properties(asset_streaming PROPERTIES
            LABELS "vulkan;assets"
            TIMEOUT 120
            SKIP_RETURN_CODE 77
        )
        set_tests_properties(sky_clouds PROPERTIES
            LABELS "vulkan;render;sky"
            TIMEOUT 60
            SKIP_RETURN_CODE 77
        )
        set_tests_properties(ground_debris PROPERTIES
            LABELS "vulkan;render;ground"
            TIMEOUT 60
            SKIP_RETURN_CODE 77
        )
        if(SOKOBAN_ENABLE_DEVELOPER_TOOLS)
            if(SOKOBAN_TEST_RUNNERS)
                add_test(NAME thumbnail_loading_budget COMMAND
                    sokoban_vulkan_tests vulkan_smoke --thumbnail-loading-budget)
            else()
                add_test(NAME thumbnail_loading_budget COMMAND
                    sokoban_vulkan_smoke_tests --thumbnail-loading-budget)
            endif()
            set_tests_properties(thumbnail_loading_budget PROPERTIES
                LABELS "vulkan;editor;assets" TIMEOUT 30 SKIP_RETURN_CODE 77)
        endif()
        sokoban_add_test(NAME text_rendering
            STANDALONE TARGET sokoban_text_rendering_tests
            LIBS sokoban_render_vulkan sokoban_ui
            SOURCES tests/TextRenderingTests.cpp
            DEFINITIONS SOKOBAN_TEXT_TEST_ASSETS="$<TARGET_FILE_DIR:sokoban>/assets"
            DEPENDS sokoban_content
        )
        if(SOKOBAN_DEVELOPER_TOOLS_ENABLED)
            target_include_directories(sokoban_text_rendering_tests SYSTEM PRIVATE third_party/imgui)
        endif()
        set_tests_properties(text_rendering PROPERTIES LABELS "vulkan;text" TIMEOUT 60 SKIP_RETURN_CODE 77)
        sokoban_add_test(NAME preview_rendering
            STANDALONE TARGET sokoban_preview_rendering_tests
            LIBS sokoban_render_vulkan sokoban_ui
            SOURCES tests/PreviewRenderingTests.cpp
            DEFINITIONS
                SOKOBAN_PREVIEW_TEST_ASSETS="$<TARGET_FILE_DIR:sokoban>/assets"
                SOKOBAN_TEST_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}"
            DEPENDS sokoban_content
        )
        if(SOKOBAN_DEVELOPER_TOOLS_ENABLED)
            target_include_directories(sokoban_preview_rendering_tests SYSTEM PRIVATE third_party/imgui)
        endif()
        set_tests_properties(preview_rendering PROPERTIES LABELS "vulkan;render" TIMEOUT 60)
        add_test(NAME maker_thumbnail_gpu COMMAND sokoban_preview_rendering_tests --maker-thumbnail)
        set_tests_properties(maker_thumbnail_gpu PROPERTIES LABELS "vulkan;render;ui" TIMEOUT 60)
        add_test(NAME thumbnail_studio_gpu COMMAND sokoban_preview_rendering_tests --thumbnail-studio)
        set_tests_properties(thumbnail_studio_gpu PROPERTIES LABELS "vulkan;render;ui" TIMEOUT 60)
        add_test(NAME ice_translucency COMMAND sokoban_preview_rendering_tests --ice-translucency)
        set_tests_properties(ice_translucency PROPERTIES LABELS "vulkan;render" TIMEOUT 60)
        add_test(NAME maker_wiring_projection COMMAND sokoban_preview_rendering_tests --maker-wiring)
        set_tests_properties(maker_wiring_projection PROPERTIES LABELS "vulkan;render;ui" TIMEOUT 60)
        add_test(NAME ui_color_gradient_gpu COMMAND sokoban_preview_rendering_tests --ui-color-gradient)
        add_test(NAME menu_overlays_gpu COMMAND sokoban_preview_rendering_tests --menu-overlays)
        set_tests_properties(menu_overlays_gpu PROPERTIES LABELS "vulkan;render;ui" TIMEOUT 120)
        set_tests_properties(ui_color_gradient_gpu PROPERTIES LABELS "vulkan;render;ui" TIMEOUT 60)
        add_test(NAME resize_preview_gpu
            COMMAND sokoban_preview_rendering_tests --resize-preview
        )
        set_tests_properties(resize_preview_gpu PROPERTIES LABELS "vulkan;render" TIMEOUT 60)
        add_test(NAME enemy_gates_gpu
            COMMAND sokoban_preview_rendering_tests --enemy-gates
        )
        set_tests_properties(enemy_gates_gpu PROPERTIES LABELS "vulkan;render;gameplay" TIMEOUT 60)
        add_test(NAME interaction_outlines
            COMMAND sokoban_preview_rendering_tests --interaction-outlines
        )
        set_tests_properties(interaction_outlines PROPERTIES LABELS "vulkan;render" TIMEOUT 60)
        add_test(NAME water_entry_ripples
            COMMAND sokoban_preview_rendering_tests --water-entry-ripples
        )
        set_tests_properties(water_entry_ripples PROPERTIES LABELS "vulkan;render;water" TIMEOUT 60)
        add_test(NAME sunken_rocks
            COMMAND sokoban_preview_rendering_tests --sunken-rocks
        )
        set_tests_properties(sunken_rocks PROPERTIES LABELS "vulkan;render;water" TIMEOUT 60)
        add_test(NAME sunken_object_shorelines
            COMMAND sokoban_preview_rendering_tests --sunken-object-shorelines
        )
        set_tests_properties(sunken_object_shorelines PROPERTIES LABELS "vulkan;render;water" TIMEOUT 60)
        add_test(NAME water_streams
            COMMAND sokoban_preview_rendering_tests --water-streams
        )
        set_tests_properties(water_streams PROPERTIES LABELS "vulkan;render;water" TIMEOUT 60)
        add_test(NAME rock_scratches
            COMMAND sokoban_preview_rendering_tests --rock-scratches
        )
        set_tests_properties(rock_scratches PROPERTIES LABELS "vulkan;render;ground" TIMEOUT 60)
        add_test(NAME four_layer_splat
            COMMAND sokoban_preview_rendering_tests --four-layer-splat
        )
        set_tests_properties(four_layer_splat PROPERTIES LABELS "vulkan;render;ground" TIMEOUT 60)
        add_test(NAME ground_seams
            COMMAND sokoban_preview_rendering_tests --ground-seams
        )
        set_tests_properties(ground_seams PROPERTIES LABELS "vulkan;render;ground" TIMEOUT 60)
        add_test(NAME island_mist
            COMMAND sokoban_preview_rendering_tests --island-mist
        )
        set_tests_properties(island_mist PROPERTIES LABELS "vulkan;render" TIMEOUT 60)
        add_test(NAME weather_render
            COMMAND sokoban_preview_rendering_tests --weather
        )
        set_tests_properties(weather_render PROPERTIES LABELS "vulkan;render" TIMEOUT 120)
        add_test(NAME cloud_light
            COMMAND sokoban_preview_rendering_tests --cloud-light
        )
        set_tests_properties(cloud_light PROPERTIES LABELS "vulkan;render" TIMEOUT 60)
        add_test(NAME island_shadow_render
            COMMAND sokoban_preview_rendering_tests --island-shadow
        )
        set_tests_properties(island_shadow_render PROPERTIES LABELS "vulkan;render" TIMEOUT 60)
        add_test(NAME robot_animation
            COMMAND sokoban_preview_rendering_tests --robot-animation
        )
        set_tests_properties(robot_animation PROPERTIES LABELS "vulkan;render;animation" TIMEOUT 60)
        add_test(NAME application_validation_teardown
            COMMAND "${CMAKE_COMMAND}"
                "-DSOKOBAN_EXECUTABLE=$<TARGET_FILE:sokoban>"
                "-DSOKOBAN_SAVE_DIRECTORY=${CMAKE_CURRENT_BINARY_DIR}/test-output/application-validation-teardown/$<CONFIG>"
                -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/VerifyValidationTeardownExit.cmake"
        )
        set_tests_properties(application_validation_teardown PROPERTIES
            LABELS "vulkan;smoke"
            TIMEOUT 40
        )
        if(SOKOBAN_ENABLE_SANITIZERS)
            # Every test labelled "vulkan" initializes SDL/X11 and Vulkan, and
            # needs the third-party leak suppressions. The application child
            # inherits this environment from the CMake teardown verifier.
            # Selected by label rather than by name: this used to be a list of
            # test names, and six suites added after it was written were never
            # put on it, so each of them failed the leak check.
            get_property(sokoban_declared_tests DIRECTORY PROPERTY TESTS)
            foreach(sokoban_declared_test IN LISTS sokoban_declared_tests)
                get_test_property(${sokoban_declared_test} LABELS
                    sokoban_declared_test_labels)
                if("vulkan" IN_LIST sokoban_declared_test_labels)
                    set_property(TEST ${sokoban_declared_test}
                        APPEND PROPERTY ENVIRONMENT
                        "LSAN_OPTIONS=suppressions=${CMAKE_CURRENT_SOURCE_DIR}/tests/lsan.supp")
                endif()
            endforeach()
        endif()
    endif()

    # Header-only and dependency-free: the point is that the flags a CI gate
    # is built on cannot silently mean nothing. It links nothing of its own;
    # the shared runner brings the libraries, which it does not use.
    sokoban_add_test(NAME command_line
        SOURCES tests/CommandLineOptionsTests.cpp
    )
    # Also header-only. Math and Geometry underpin projection, skinning,
    # picking and (soon) culling, so their conventions are pinned here rather
    # than discovered from a wrong-looking frame.
    sokoban_add_test(NAME math
        SOURCES tests/MathTests.cpp
    )
    sokoban_add_test(NAME geometry
        SOURCES tests/GeometryTests.cpp
    )
    sokoban_add_test(NAME rules
        LIBS sokoban_core
        SOURCES tests/RulesTests.cpp
    )
    sokoban_add_test(NAME sinking_star_rules
        LIBS sokoban_core sokoban_level_tools
        SOURCES tests/SinkingStarRulesTests.cpp
    )
    sokoban_add_test(NAME pistons
        LIBS sokoban_core
        SOURCES tests/PistonTests.cpp tests/PistonEdgeTests.cpp
        DEFINITIONS SOKOBAN_TEST_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}"
    )
    sokoban_add_test(NAME beams
        LIBS sokoban_core
        SOURCES tests/BeamsTests.cpp
    )
    sokoban_add_test(NAME puzzle
        LIBS sokoban_core
        SOURCES tests/PuzzleTests.cpp
    )
    sokoban_add_test(NAME puzzle_catalog
        LIBS sokoban_core
        SOURCES tests/PuzzleCatalogTests.cpp
    )
    sokoban_add_test(NAME overworld_map
        LIBS sokoban_core
        SOURCES tests/OverworldMapTests.cpp
    )
    sokoban_add_test(NAME gameplay_session
        LIBS sokoban_core
        SOURCES tests/GameplaySessionTests.cpp
    )
    # Standalone because it replaces global operator new and delete to measure
    # allocations, which must not apply to the suites sharing a runner.
    sokoban_add_test(NAME player_profile STANDALONE TARGET sokoban_profile_tests
        LIBS sokoban_core sokoban_json
        SOURCES tests/PlayerProfileTests.cpp
        DEFINITIONS SOKOBAN_ENABLE_TEST_HOOKS=1
    )
    sokoban_add_test(NAME save_slots
        LIBS sokoban_core sokoban_json
        SOURCES tests/SaveSlotManagerTests.cpp
    )
    sokoban_add_test(NAME shell_flow
        LIBS sokoban_ui
        SOURCES tests/ShellFlowTests.cpp
    )
    sokoban_add_test(NAME input
        LIBS sokoban_core
        SOURCES tests/InputTests.cpp
    )
    sokoban_add_test(NAME localization
        LIBS sokoban_core
        ASSET_DIR
        SOURCES tests/LocalizationTests.cpp
    )
    sokoban_add_test(NAME image_data
        LIBS sokoban_core
        ASSET_DIR
        SOURCES tests/ImageDataTests.cpp
    )
    sokoban_add_test(NAME ui
        LIBS sokoban_ui
        ASSET_DIR
        SOURCES tests/UiTests.cpp
    )
    sokoban_add_test(NAME maker_view
        LIBS sokoban_ui
        ASSET_DIR
        SOURCES tests/MakerViewTests.cpp
    )
    sokoban_add_test(NAME maker_tile_graph
        LIBS sokoban_ui
        ASSET_DIR
        SOURCES tests/MakerTileGraphTests.cpp
    )
    # Whole Maker interactions through a host with no window and no GPU.
    sokoban_add_test(NAME maker_controller
        LIBS sokoban_ui
        ASSET_DIR
        SOURCES tests/MakerControllerTests.cpp
    )
    sokoban_add_test(NAME ui_text_edit
        LIBS sokoban_ui
        SOURCES tests/UiTextEditTests.cpp
    )
    sokoban_add_test(NAME ui_text_field
        LIBS sokoban_ui
        ASSET_DIR
        SOURCES tests/UiTextFieldTests.cpp
    )
    sokoban_add_test(NAME ui_color_picker
        LIBS sokoban_ui
        ASSET_DIR
        SOURCES tests/UiColorPickerTests.cpp
    )
    sokoban_add_test(NAME sdl_text_input
        LIBS sokoban_ui
        SOURCES tests/SdlTextInputTests.cpp
    )
    sokoban_add_test(NAME demo_screen
        LIBS sokoban_ui
        ASSET_DIR
        SOURCES tests/DemoScreenTests.cpp
    )
    sokoban_add_test(NAME title
        LIBS sokoban_ui
        ASSET_DIR
        SOURCES tests/TitleScreenTests.cpp
    )
    if(NOT SOKOBAN_HEADLESS_TESTS_ONLY)
        sokoban_add_test(NAME vulkan_device_selection
            LIBS sokoban_render_vulkan
            SOURCES tests/VulkanDeviceSelectionTests.cpp
        )
        # Needs no device: vkCheck only formats and throws.
        sokoban_add_test(NAME vulkan_diagnostics
            LIBS sokoban_render_vulkan
            SOURCES tests/VulkanDiagnosticsTests.cpp
        )
    endif()
    sokoban_add_test(NAME input_router
        LIBS sokoban_ui
        SOURCES tests/InputRouterTests.cpp
    )
    sokoban_add_test(NAME graphics_presets
        LIBS sokoban_core
        SOURCES tests/GraphicsPresetsTests.cpp
    )
    sokoban_add_test(NAME settings_coordinator
        LIBS sokoban_core
        SOURCES tests/SettingsCoordinatorTests.cpp
    )
    sokoban_add_test(NAME campaign_session
        LIBS sokoban_core
        SOURCES tests/CampaignSessionTests.cpp
    )
    sokoban_add_test(NAME world_transition
        LIBS sokoban_core
        SOURCES tests/WorldTransitionTests.cpp
    )
    sokoban_add_test(NAME gameplay_loop
        LIBS sokoban_core
        SOURCES tests/GameplayLoopTests.cpp
    )
    sokoban_add_test(NAME action_feedback
        LIBS sokoban_core
        ASSETS_ENV
        SOURCES tests/ActionFeedbackTests.cpp
    )
    sokoban_add_test(NAME footfalls
        LIBS sokoban_core
        ASSETS_ENV
        SOURCES tests/FootfallTests.cpp
    )
    sokoban_add_test(NAME atmospheric_audio
        LIBS sokoban_core
        SOURCES tests/AtmosphericAudioTests.cpp
        DEFINITIONS SOKOBAN_ENABLE_TEST_HOOKS=1
    )
    sokoban_add_test(NAME gameplay_audio_motion
        LIBS sokoban_core
        SOURCES tests/GameplayAudioMotionTests.cpp
    )
    sokoban_add_test(NAME combat_audio
        LIBS sokoban_core
        ASSETS_ENV
        SOURCES tests/CombatAudioTests.cpp
    )
    sokoban_add_test(NAME physical_audio
        LIBS sokoban_core
        SOURCES tests/PhysicalAudioTests.cpp
    )
    sokoban_add_test(NAME hero_audio
        LIBS sokoban_core
        SOURCES tests/HeroAudioTests.cpp
    )
    sokoban_add_test(NAME mechanism_audio
        LIBS sokoban_core
        SOURCES tests/MechanismAudioTests.cpp
    )
    sokoban_add_test(NAME interaction_audio
        LIBS sokoban_core
        SOURCES tests/InteractionAudioTests.cpp
    )
    sokoban_add_test(NAME frame_pacing
        LIBS sokoban_core
        SOURCES tests/FramePacingTests.cpp
    )
    if(NOT SOKOBAN_HEADLESS_TESTS_ONLY)
        sokoban_add_test(NAME frame_descriptor_sync
            LIBS sokoban_render_vulkan
            SOURCES tests/FrameDescriptorSyncTests.cpp
        )
    endif()
    sokoban_add_test(NAME frame_resource_tracker
        LIBS sokoban_core
        SOURCES tests/FrameResourceTrackerTests.cpp
    )
    sokoban_add_test(NAME frame_time_telemetry
        LIBS sokoban_core
        SOURCES tests/FrameTimeTelemetryTests.cpp
    )
    sokoban_add_test(NAME profiler
        LIBS sokoban_core
        SOURCES tests/ProfilerTests.cpp
    )
    sokoban_add_test(NAME performance_analysis
        LIBS sokoban_core
        SOURCES tests/PerformanceAnalysisTests.cpp
    )
    sokoban_add_test(NAME performance_session
        LIBS sokoban_core sokoban_json
        SOURCES tests/PerformanceSessionRecorderTests.cpp
    )
    sokoban_add_test(NAME gameplay_route
        LIBS sokoban_core sokoban_json
        SOURCES tests/GameplayRouteTests.cpp
    )
    sokoban_add_test(NAME demo
        LIBS sokoban_level_tools sokoban_json
        SOURCES tests/DemoTests.cpp
    )
    sokoban_add_test(NAME solution_route
        LIBS sokoban_core sokoban_json
        SOURCES tests/SolutionRouteTests.cpp
        DEFINITIONS SOKOBAN_TEST_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}"
    )
    sokoban_add_test(NAME scene_preparation_allocations
        STANDALONE TARGET sokoban_scene_preparation_allocation_tests
        LIBS sokoban_ui
        ASSET_DIR
        SOURCES tests/ScenePreparationAllocationTests.cpp
    )
    sokoban_add_test(NAME maker_frame_allocations
        STANDALONE TARGET sokoban_maker_frame_allocation_tests
        LIBS sokoban_ui sokoban_allocation_tracker
        ASSET_DIR
        SOURCES tests/MakerFrameAllocationTests.cpp
    )
    sokoban_add_test(NAME renderer_reconfiguration
        LIBS sokoban_core
        SOURCES tests/RendererReconfigurationTests.cpp
    )
    sokoban_add_test(NAME iso_scene_preparer
        LIBS sokoban_core
        SOURCES tests/IsoScenePreparerTests.cpp
    )
    sokoban_add_test(NAME puzzle_editor
        LIBS sokoban_core
        SOURCES tests/PuzzleEditorTests.cpp
    )
    sokoban_add_test(NAME maker_session
        LIBS sokoban_core
        SOURCES tests/MakerSessionTests.cpp
    )
    sokoban_add_test(NAME mood_library
        LIBS sokoban_core
        SOURCES tests/MoodLibraryTests.cpp
        DEFINITIONS SOKOBAN_ENABLE_TEST_HOOKS=1
    )
    sokoban_add_test(NAME campaign_library
        LIBS sokoban_core
        SOURCES tests/CampaignLibraryTests.cpp
        DEFINITIONS SOKOBAN_ENABLE_TEST_HOOKS=1 "SOKOBAN_TEST_CAMPAIGN=\"${CMAKE_CURRENT_SOURCE_DIR}/campaign\""
    )
    sokoban_add_test(NAME maker_draft_store
        LIBS sokoban_core
        SOURCES tests/MakerDraftStoreTests.cpp
        DEFINITIONS SOKOBAN_ENABLE_TEST_HOOKS=1
    )
    sokoban_add_test(NAME maker_recovery_store
        LIBS sokoban_core
        SOURCES tests/MakerRecoveryStoreTests.cpp
        DEFINITIONS SOKOBAN_ENABLE_TEST_HOOKS=1
    )
    sokoban_add_test(NAME maker_autosave_writer
        LIBS sokoban_core
        SOURCES tests/MakerAutosaveWriterTests.cpp
    )
    if(SOKOBAN_ENABLE_DEVELOPER_TOOLS AND NOT SOKOBAN_HEADLESS_TESTS_ONLY)
        sokoban_add_test(NAME puzzle_editor_debug_ui
            STANDALONE TARGET sokoban_puzzle_editor_debug_ui_tests
            LIBS sokoban_render_vulkan sokoban_allocation_tracker
            SOURCES tests/PuzzleEditorDebugUiTests.cpp
        )
        target_include_directories(sokoban_puzzle_editor_debug_ui_tests SYSTEM PRIVATE
            third_party/imgui)
        sokoban_add_test(NAME developer_windows
            STANDALONE TARGET sokoban_developer_window_tests
            LIBS sokoban_render_vulkan sokoban_allocation_tracker
            SOURCES tests/DeveloperWindowTests.cpp
        )
        target_include_directories(sokoban_developer_window_tests SYSTEM PRIVATE
            third_party/imgui)
        set_tests_properties(puzzle_editor_debug_ui developer_windows PROPERTIES
            LABELS "editor;imgui" TIMEOUT 30 SKIP_RETURN_CODE 77)
    endif()
    sokoban_add_test(NAME decoration_mesh_catalog
        LIBS sokoban_core
        SOURCES tests/DecorationMeshCatalogTests.cpp
    )
    sokoban_add_test(NAME decoration_gizmo
        LIBS sokoban_core
        SOURCES tests/DecorationGizmoTests.cpp
    )
    sokoban_add_test(NAME tile_decoration_assets
        LIBS sokoban_core
        ASSETS_ENV
        SOURCES tests/TileDecorationAssetsTests.cpp
    )
    sokoban_add_test(NAME editor_interaction
        LIBS sokoban_core
        SOURCES tests/EditorInteractionTests.cpp
    )
    sokoban_add_test(NAME animation_controller
        LIBS sokoban_core
        SOURCES tests/AnimationControllerTests.cpp
    )
    sokoban_add_test(NAME gltf_dependencies
        LIBS sokoban_core
        SOURCES tests/GltfDependencyTests.cpp
    )
    sokoban_add_test(NAME minecart_assets
        LIBS sokoban_core
        ASSETS_ENV
        SOURCES tests/MinecartAssetTests.cpp
    )
    sokoban_add_test(NAME robot_assets
        LIBS sokoban_core
        ASSETS_ENV
        SOURCES tests/RobotAssetTests.cpp
    )
    sokoban_add_test(NAME runtime_texture_catalog
        LIBS sokoban_core
        ASSET_DIR
        SOURCES tests/RuntimeTextureCatalogTests.cpp
    )
    sokoban_add_test(NAME compressed_texture_artifact
        LIBS sokoban_core
        SOURCES tests/CompressedTextureArtifactTests.cpp
    )
    sokoban_add_test(NAME tonemap
        LIBS sokoban_core
        SOURCES tests/TonemapTests.cpp
    )
    sokoban_add_test(NAME pbr_material
        LIBS sokoban_core
        SOURCES tests/PbrMaterialTests.cpp
    )
    sokoban_add_test(NAME ssao_math
        LIBS sokoban_core
        SOURCES tests/SsaoMathTests.cpp
    )
    sokoban_add_test(NAME atmosphere_math
        LIBS sokoban_core
        SOURCES tests/AtmosphereMathTests.cpp
    )
    sokoban_add_test(NAME animation_catalog
        LIBS sokoban_core
        ASSETS_ENV
        SOURCES tests/AnimationCatalogTests.cpp
    )
    sokoban_add_test(NAME animation_event_sequencer
        LIBS sokoban_core
        ASSETS_ENV
        SOURCES tests/AnimationEventSequencerTests.cpp
    )
    sokoban_add_test(NAME asset_manifest
        LIBS sokoban_core sokoban_json
        ASSETS_ENV
        SOURCES tests/AssetManifestTests.cpp
    )
    sokoban_add_test(NAME asset_manifest_editor
        LIBS sokoban_core
        ASSETS_ENV
        SOURCES tests/AssetManifestEditorTests.cpp
        DEFINITIONS SOKOBAN_ENABLE_TEST_HOOKS=1
    )
    sokoban_add_test(NAME presentation
        LIBS sokoban_core
        SOURCES tests/PresentationTests.cpp
    )
    sokoban_add_test(NAME particles
        LIBS sokoban_core
        SOURCES tests/ParticleSystemTests.cpp
    )
    sokoban_add_test(NAME performance_fixtures
        LIBS sokoban_core
        ASSETS_ENV
        SOURCES tests/PerformanceFixturesTests.cpp
    )
    sokoban_add_test(NAME asset_requirements
        LIBS sokoban_core
        SOURCES tests/AssetRequirementsTests.cpp
    )
    sokoban_add_test(NAME asset_load_state
        LIBS sokoban_core
        SOURCES tests/AssetLoadStateTests.cpp
    )
    sokoban_add_test(NAME residency_budget
        LIBS sokoban_core
        SOURCES tests/ResidencyBudgetTests.cpp
    )
    sokoban_add_test(NAME asset_load_scheduler
        LIBS sokoban_core
        SOURCES tests/AssetLoadSchedulerTests.cpp
    )
    sokoban_add_test(NAME geometry_suballocator
        LIBS sokoban_core
        SOURCES tests/GeometrySuballocatorTests.cpp
    )
    sokoban_add_test(NAME upload_ring_allocator
        LIBS sokoban_core
        SOURCES tests/UploadRingAllocatorTests.cpp
    )
    sokoban_add_test(NAME material_range_allocator
        LIBS sokoban_core
        SOURCES tests/MaterialRangeAllocatorTests.cpp
    )
    sokoban_add_test(NAME gpu_skinning
        LIBS sokoban_core
        ASSET_DIR
        SOURCES tests/GpuSkinningTests.cpp
    )
    sokoban_add_test(NAME gpu_material
        LIBS sokoban_core
        SOURCES tests/GpuMaterialTests.cpp
    )
    # Reads the layout out of the .spv modules the build just produced and
    # compares it to offsetof() on the matching struct, so the GLSL and C++
    # descriptions of each GPU block cannot drift apart unnoticed. Needs the
    # shaders built, and needs to be told where they landed - SHADER_OUTPUT_DIR
    # has no $<CONFIG> component, so one path serves every configuration.
    if(NOT SOKOBAN_HEADLESS_TESTS_ONLY)
        sokoban_add_test(NAME gpu_abi
            LIBS sokoban_core
            SOURCES tests/GpuAbiTests.cpp
            DEFINITIONS SOKOBAN_TEST_SHADER_DIR="${SHADER_OUTPUT_DIR}"
            DEPENDS sokoban_shaders
        )
    endif()
    # Reads DrawMode.glsl as text and compares it to DrawMaterialMode. Needs
    # the shader *source* directory, not the compiled one: the value it checks
    # is folded into a branch by the optimizer and cannot be read back out of
    # SPIR-V, so the header itself is the only place to see it.
    sokoban_add_test(NAME draw_mode
        LIBS sokoban_core
        SOURCES tests/DrawModeTests.cpp
        DEFINITIONS SOKOBAN_TEST_SHADER_INCLUDE_DIR="${SHADER_INCLUDE_DIR}"
    )
    sokoban_add_test(NAME scene_draw_lanes
        LIBS sokoban_core
        SOURCES tests/SceneDrawLanesTests.cpp
    )
    sokoban_add_test(NAME weather_look
        LIBS sokoban_core
        SOURCES tests/WeatherLookTests.cpp
    )
    # Reads SkyCloudLayer.glsl as text and compares its constants to the CPU
    # twin's, as draw_mode does for DrawMode.glsl.
    sokoban_add_test(NAME sky_cloud_layer
        LIBS sokoban_core
        SOURCES tests/SkyCloudLayerTests.cpp
        DEFINITIONS SOKOBAN_TEST_SHADER_INCLUDE_DIR="${SHADER_INCLUDE_DIR}"
    )
    sokoban_add_test(NAME ambient_motes
        LIBS sokoban_core
        SOURCES tests/AmbientMotesTests.cpp
    )
    sokoban_add_test(NAME effect_lights
        LIBS sokoban_core
        SOURCES tests/EffectLightsTests.cpp
    )
    sokoban_add_test(NAME beam_effects
        LIBS sokoban_core
        SOURCES tests/BeamEffectsTests.cpp
    )
    # Reads IslandShadow.glsl and SceneFrame.glsl to hold the grid's size to
    # the lanes', as sky_cloud_layer does for the clouds' constants.
    sokoban_add_test(NAME island_shadow
        LIBS sokoban_core
        SOURCES tests/IslandShadowTests.cpp
        DEFINITIONS SOKOBAN_TEST_SHADER_INCLUDE_DIR="${SHADER_INCLUDE_DIR}"
    )
    sokoban_add_test(NAME water_cell_cache
        LIBS sokoban_core
        SOURCES tests/WaterCellCacheTests.cpp
    )
    # Also reads BackgroundIslandSurface.glsl and the script that builds the
    # models as text, to hold their material numbers to one another.
    sokoban_add_test(NAME background_islands
        LIBS sokoban_core
        SOURCES tests/BackgroundIslandsTests.cpp
        ASSET_DIR
        DEFINITIONS
            SOKOBAN_TEST_SHADER_INCLUDE_DIR="${SHADER_INCLUDE_DIR}"
            SOKOBAN_TEST_TOOLS_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tools"
    )
    sokoban_add_test(NAME background_island_bake
        LIBS sokoban_core sokoban_json
        SOURCES tests/BackgroundIslandBakeTests.cpp
        ASSETS_ENV
    )
    sokoban_add_test(NAME nine_slice
        LIBS sokoban_core
        SOURCES tests/NineSliceTests.cpp
    )
    sokoban_add_test(NAME texture_descriptor_space
        LIBS sokoban_core
        SOURCES tests/TextureDescriptorSpaceTests.cpp
    )
    if(NOT SOKOBAN_HEADLESS_TESTS_ONLY)
        # Header-only and constexpr; it needs the Vulkan enums, not a device.
        sokoban_add_test(NAME texture_upload_plan
            LIBS sokoban_render_vulkan
            SOURCES tests/TextureUploadPlanTests.cpp
        )
    endif()
    sokoban_add_test(NAME opaque_draw_sorter
        LIBS sokoban_core
        SOURCES tests/OpaqueDrawSorterTests.cpp
    )
    sokoban_add_test(NAME ground_geometry
        LIBS sokoban_core
        SOURCES tests/GroundGeometryTests.cpp
    )
    sokoban_add_test(NAME cliff_wall_geometry
        LIBS sokoban_core
        SOURCES tests/CliffWallGeometryTests.cpp
    )
    sokoban_add_test(NAME ground_body
        LIBS sokoban_core sokoban_json
        SOURCES tests/GroundBodyTests.cpp
        ASSETS_ENV
    )
    sokoban_add_test(NAME ground_tile_geometry
        LIBS sokoban_core sokoban_json
        SOURCES tests/GroundTileGeometryTests.cpp
        ASSETS_ENV
    )
    sokoban_add_test(NAME ground_mesh_geometry
        LIBS sokoban_core
        SOURCES tests/GroundMeshGeometryTests.cpp
        ASSETS_ENV
    )
    sokoban_add_test(NAME ground_rim_surface_cache
        LIBS sokoban_core
        SOURCES tests/GroundRimSurfaceCacheTests.cpp
    )
    sokoban_add_test(NAME processed_ground_artifact
        LIBS sokoban_core
        SOURCES tests/ProcessedGroundArtifactTests.cpp
    )
    sokoban_add_test(NAME indexed_mesh_optimization
        LIBS sokoban_core
        SOURCES tests/IndexedMeshOptimizationTests.cpp
    )
    sokoban_add_test(NAME ground_chunk_geometry
        LIBS sokoban_core
        SOURCES tests/GroundChunkGeometryTests.cpp
    )
    sokoban_add_test(NAME board_ground_geometry
        STANDALONE TARGET sokoban_board_ground_geometry_tests
        LIBS sokoban_core
        SOURCES tests/BoardGroundGeometryTests.cpp
    )
    sokoban_add_test(NAME tasks
        LIBS sokoban_core
        SOURCES tests/TaskSystemTests.cpp
        DEFINITIONS SOKOBAN_ENABLE_TEST_HOOKS=1
    )
    sokoban_add_test(NAME logging
        LIBS sokoban_core
        SOURCES tests/LogTests.cpp
    )
    sokoban_add_test(NAME crash_diagnostics
        LIBS sokoban_core
        SOURCES tests/CrashDiagnosticsTests.cpp
    )
    sokoban_add_test(NAME frame_arena
        LIBS sokoban_core
        SOURCES tests/FrameArenaTests.cpp
    )
    sokoban_add_test(NAME atomic_file
        LIBS sokoban_core
        SOURCES tests/AtomicFileTests.cpp
        DEFINITIONS SOKOBAN_ENABLE_TEST_HOOKS=1
    )
    sokoban_add_test(NAME puzzle_project_store
        LIBS sokoban_core
        SOURCES tests/PuzzleProjectStoreTests.cpp
        DEFINITIONS SOKOBAN_TEST_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}"
                    SOKOBAN_ENABLE_TEST_HOOKS=1
    )
    sokoban_add_test(NAME overworld_map_editor
        LIBS sokoban_core sokoban_json
        SOURCES tests/OverworldMapEditorTests.cpp
    )
    sokoban_add_test(NAME content_pipeline
        LIBS sokoban_core
        SOURCES tests/ContentPipelineTests.cpp
    )
    if(WIN32 AND MSVC)
        # The staged package includes nested asset names below the system temp
        # directory, which can put the full filename past the legacy path limit.
        if(SOKOBAN_TEST_RUNNERS)
            target_sources(sokoban_tests PRIVATE resources/WindowsLongPaths.manifest)
        else()
            target_sources(sokoban_content_pipeline_tests PRIVATE resources/WindowsLongPaths.manifest)
        endif()
    endif()
    sokoban_add_test(NAME dev_session
        LIBS sokoban_core
        SOURCES tests/DevSessionTests.cpp
    )
    sokoban_add_test(NAME tuning
        LIBS sokoban_core
        SOURCES tests/TuningTests.cpp
        DEFINITIONS SOKOBAN_TEST_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}"
    )
    sokoban_add_test(NAME source_watcher
        LIBS sokoban_core
        SOURCES tests/SourceWatcherTests.cpp
    )
    sokoban_add_test(NAME level_tool
        LIBS sokoban_level_tools
        SOURCES tests/LevelToolTests.cpp
        DEFINITIONS SOKOBAN_TEST_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}"
    )
    if(TARGET sokoban_sinking_star_check)
        # Two small boards of our own in the format of those puzzles.
        foreach(check compare play)
            add_test(NAME sinking_star_${check} COMMAND "${Python3_EXECUTABLE}"
                "${CMAKE_CURRENT_SOURCE_DIR}/tools/sinking_star/sinking_star.py"
                --puzzles "${CMAKE_CURRENT_SOURCE_DIR}/tools/sinking_star/example"
                --program "$<TARGET_FILE:sokoban_sinking_star_check>" ${check})
        endforeach()
        # Whether a puzzle that was studied is recognized.
        add_test(NAME sinking_star_study COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/tools/sinking_star/test_study.py")
    endif()
    sokoban_add_test(NAME board_solver
        LIBS sokoban_level_tools
        SOURCES tests/BoardSolverTests.cpp
        DEFINITIONS SOKOBAN_TEST_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}"
    )
    # Requires a passing current recording or an explicit current draft
    # exception for every puzzle screen, in all test/CI configurations.
    sokoban_add_test(NAME solution_replay
        LIBS sokoban_core
        SOURCES tests/SolutionReplayTests.cpp
        DEFINITIONS SOKOBAN_TEST_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}"
                    SOKOBAN_ENABLE_TEST_HOOKS=1
    )
    set(SOKOBAN_SHADER_HOT_RELOAD_TEST_DEFINITIONS)
    if(NOT SOKOBAN_HEADLESS_TESTS_ONLY)
        # Also exercises the real compiler when the build has one.
        set(SOKOBAN_SHADER_HOT_RELOAD_TEST_DEFINITIONS
            SOKOBAN_TEST_GLSLC="${GLSLC_EXECUTABLE}"
            SOKOBAN_TEST_SHADER_SOURCE_DIR="${SHADER_SOURCE_DIR}")
    endif()
    sokoban_add_test(NAME shader_hot_reload
        LIBS sokoban_core
        SOURCES tests/ShaderHotReloadTests.cpp
        DEFINITIONS ${SOKOBAN_SHADER_HOT_RELOAD_TEST_DEFINITIONS}
    )
    sokoban_add_test(NAME splat_canvas
        LIBS sokoban_core
        SOURCES tests/SplatCanvasTests.cpp
    )
    sokoban_add_test(NAME splat_painter
        LIBS sokoban_core
        SOURCES tests/SplatPainterTests.cpp
    )
    sokoban_add_test(NAME overworld_splat_tiling
        LIBS sokoban_core
        SOURCES tests/OverworldSplatTilingTests.cpp
    )
    sokoban_add_test(NAME png_writer
        LIBS sokoban_core
        SOURCES tests/PngWriterTests.cpp
    )
    sokoban_add_test(NAME ground_pick
        LIBS sokoban_core
        SOURCES tests/GroundPickTests.cpp
    )
    sokoban_add_test(NAME action_plan
        LIBS sokoban_core
        SOURCES tests/ActionPlanTests.cpp
    )
    sokoban_add_test(NAME action_scheduler
        LIBS sokoban_core
        SOURCES tests/ActionSchedulerTests.cpp
    )
    sokoban_add_test(NAME reservation
        LIBS sokoban_core
        SOURCES tests/ReservationTests.cpp
    )
    sokoban_add_test(NAME state_delta
        LIBS sokoban_core
        SOURCES tests/StateDeltaTests.cpp
    )
    sokoban_add_test(NAME tile_thumbnail_bake
        LIBS sokoban_core
        SOURCES tests/TileThumbnailBakeTests.cpp
    )
    if(WIN32 AND NOT SOKOBAN_HEADLESS_TESTS_ONLY)
        find_program(SOKOBAN_POWERSHELL_EXECUTABLE NAMES powershell REQUIRED)
        add_executable(sokoban_package_validation_fixture
            tests/PackageValidationFixture.cpp
        )
        sokoban_enable_warnings(sokoban_package_validation_fixture)
        add_dependencies(sokoban_package_validation_fixture sokoban)
        add_test(NAME shipping_package_validation
            COMMAND "${SOKOBAN_POWERSHELL_EXECUTABLE}"
                -NoProfile -ExecutionPolicy Bypass
                -File "${CMAKE_CURRENT_SOURCE_DIR}/cmake/VerifyShippingPackageGate.ps1"
                -Validator "${CMAKE_CURRENT_SOURCE_DIR}/packaging/ValidateShippingPackage.ps1"
                -FixtureExecutable "$<TARGET_FILE:sokoban_package_validation_fixture>"
                -ApplicationExecutable "$<TARGET_FILE:sokoban>"
                -WorkingRoot "${CMAKE_CURRENT_BINARY_DIR}/test-output/shipping-package-validation/$<CONFIG>"
                -GameVersion "${PROJECT_VERSION}"
        )
        set_tests_properties(shipping_package_validation PROPERTIES
            LABELS "packaging"
            TIMEOUT 45
        )
    endif()

    sokoban_finalize_test_runners()

    if(SOKOBAN_ENABLE_SANITIZERS)
        # The limits above are sized for ordinary builds. Instrumented Debug
        # code runs the slow suites four to five times longer than a Release
        # build - on a two-core machine vulkan_smoke took 77 s against a 30 s
        # limit, preview_rendering 79 s against 60 s, and four more finished
        # within two seconds of theirs - so a sanitizer run failed on time
        # without having found anything. Give every test four times its limit;
        # 60 s is what the CI command passes for tests that set none.
        get_property(sokoban_declared_tests DIRECTORY PROPERTY TESTS)
        foreach(sokoban_declared_test IN LISTS sokoban_declared_tests)
            get_test_property(${sokoban_declared_test} TIMEOUT
                sokoban_declared_test_timeout)
            if(NOT sokoban_declared_test_timeout)
                set(sokoban_declared_test_timeout 60)
            endif()
            math(EXPR sokoban_declared_test_timeout
                "${sokoban_declared_test_timeout} * 4")
            set_tests_properties(${sokoban_declared_test} PROPERTIES
                TIMEOUT ${sokoban_declared_test_timeout})
        endforeach()
    endif()

    if(WIN32 AND NOT SOKOBAN_HEADLESS_TESTS_ONLY)
        set(SOKOBAN_COMPREHENSIVE_PERFORMANCE_DEPENDS
            sokoban
            sokoban_performance_tests
        )
        if(TARGET sokoban_vulkan_tests)
            list(APPEND SOKOBAN_COMPREHENSIVE_PERFORMANCE_DEPENDS
                sokoban_vulkan_tests)
        endif()
        add_custom_target(performance-comprehensive
            COMMAND "${SOKOBAN_POWERSHELL_EXECUTABLE}"
                -NoProfile -ExecutionPolicy Bypass
                -File "${CMAKE_CURRENT_SOURCE_DIR}/tools/RunPerformanceSuites.ps1"
                -BuildDirectory "${CMAKE_CURRENT_BINARY_DIR}"
                -Configuration "$<CONFIG>"
                -OutputDirectory
                    "${CMAKE_CURRENT_BINARY_DIR}/performance-results/$<CONFIG>/comprehensive"
                -SkipBuild
            DEPENDS ${SOKOBAN_COMPREHENSIVE_PERFORMANCE_DEPENDS}
            USES_TERMINAL
            VERBATIM
        )
    endif()
endif()

if(SOKOBAN_BUILD_FUZZ_TESTS)
    if(NOT CMAKE_CXX_COMPILER_ID MATCHES "Clang")
        message(FATAL_ERROR
            "SOKOBAN_BUILD_FUZZ_TESTS requires Clang's libFuzzer runtime")
    endif()

    # The harness receives the libFuzzer main at link time; core gets coverage
    # instrumentation but remains usable by ordinary executables.
    foreach(library IN ITEMS sokoban_content_pipeline sokoban_core)
        target_compile_options(${library} PRIVATE
            -fsanitize=fuzzer-no-link,address,undefined -fno-omit-frame-pointer)
    endforeach()
    add_executable(sokoban_player_profile_fuzz
        tests/fuzz/PlayerProfileFuzz.cpp
    )
    target_include_directories(sokoban_player_profile_fuzz PRIVATE src)
    target_link_libraries(sokoban_player_profile_fuzz PRIVATE sokoban_core)
    target_compile_options(sokoban_player_profile_fuzz PRIVATE
        -fsanitize=fuzzer,address,undefined
        -fno-omit-frame-pointer
    )
    target_link_options(sokoban_player_profile_fuzz PRIVATE
        -fsanitize=fuzzer,address,undefined
    )
    sokoban_enable_warnings(sokoban_player_profile_fuzz)
endif()

if(NOT SOKOBAN_HEADLESS_TESTS_ONLY)
install(TARGETS sokoban
    RUNTIME DESTINATION . COMPONENT Runtime
)
if(MSVC AND SOKOBAN_INSTALL_EXTERNAL_SYMBOLS)
    install(FILES "$<TARGET_PDB_FILE:sokoban>"
        DESTINATION symbols
        COMPONENT Symbols
    )
endif()
install(
    DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/$<CONFIG>/assets/"
    DESTINATION assets
    COMPONENT Runtime
)
if(SOKOBAN_DEMO_BUILD)
    install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/packaging/DemoReadMe.txt"
        DESTINATION . RENAME "Read me.txt" COMPONENT Runtime)
endif()
install(FILES
    "${CMAKE_CURRENT_SOURCE_DIR}/third_party/SDL/LICENSE.txt"
    DESTINATION licenses
    RENAME SDL-LICENSE.txt
    COMPONENT Runtime
)
install(FILES
    "${CMAKE_CURRENT_SOURCE_DIR}/third_party/text/FreeType-LICENSE.txt"
    "${CMAKE_CURRENT_SOURCE_DIR}/third_party/text/HarfBuzz-LICENSE.txt"
    "${CMAKE_CURRENT_SOURCE_DIR}/third_party/text/HarfBuzz-GPU-LICENSE.txt"
    "${CMAKE_CURRENT_SOURCE_DIR}/third_party/text/SheenBidi-LICENSE.txt"
    "${CMAKE_CURRENT_SOURCE_DIR}/third_party/text/libunibreak-LICENSE.txt"
    "${CMAKE_CURRENT_SOURCE_DIR}/third_party/text/Unicode-LICENSE.txt"
    "${CMAKE_CURRENT_SOURCE_DIR}/third_party/text/Text-NOTICES.txt"
    DESTINATION licenses
    COMPONENT Runtime
)
install(FILES
    "${CMAKE_CURRENT_SOURCE_DIR}/third_party/miniaudio/LICENSE"
    DESTINATION licenses
    RENAME miniaudio-LICENSE.txt
    COMPONENT Runtime
)
install(FILES
    "${CMAKE_CURRENT_SOURCE_DIR}/third_party/nlohmann/LICENSE.MIT"
    DESTINATION licenses
    RENAME nlohmann-json-LICENSE.txt
    COMPONENT Runtime
)
install(FILES
    "${CMAKE_CURRENT_SOURCE_DIR}/third_party/stb/LICENSE"
    DESTINATION licenses
    RENAME stb-LICENSE.txt
    COMPONENT Runtime
)
install(FILES
    "${CMAKE_CURRENT_SOURCE_DIR}/third_party/cgltf/LICENSE.txt"
    DESTINATION licenses
    RENAME cgltf-LICENSE.txt
    COMPONENT Runtime
)
install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/third_party/meshoptimizer/LICENSE.md"
    DESTINATION licenses RENAME meshoptimizer-LICENSE.txt COMPONENT Runtime)
install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/third_party/meshoptimizer/README.sokoban.md"
    DESTINATION licenses RENAME meshoptimizer-NOTICE.md COMPONENT Runtime)

if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/third_party/imgui/LICENSE.txt")
    install(FILES
        "${CMAKE_CURRENT_SOURCE_DIR}/third_party/imgui/LICENSE.txt"
        DESTINATION licenses
        RENAME imgui-LICENSE.txt
        COMPONENT Runtime
    )
endif()

if(WIN32 AND SOKOBAN_BUILD_INSTALLER)
    find_program(SOKOBAN_INNO_SETUP_COMPILER NAMES ISCC.exe ISCC
        HINTS
            "C:/Program Files (x86)/Inno Setup 6"
            "$ENV{ProgramW6432}/Inno Setup 6"
            "$ENV{ProgramFiles}/Inno Setup 6"
    )
    if(NOT SOKOBAN_INNO_SETUP_COMPILER)
        message(FATAL_ERROR
            "SOKOBAN_BUILD_INSTALLER requires Inno Setup 6 (ISCC.exe). "
            "Install it, or use the shipping preset for ZIP-only packaging.")
    endif()
    # Stage through the Runtime install component so the installer's file list
    # cannot accidentally include the optimized executable's external PDB.
    set(SOKOBAN_INSTALLER_STAGE_DIR
        "${CMAKE_CURRENT_BINARY_DIR}/installer-stage")
    set(SOKOBAN_INSTALLER_OUTPUT_DIR
        "${CMAKE_CURRENT_BINARY_DIR}/installer")
    file(TO_CMAKE_PATH "${SOKOBAN_INSTALLER_STAGE_DIR}" SOKOBAN_INSTALLER_STAGE_DIR)
    file(TO_CMAKE_PATH "${SOKOBAN_INSTALLER_OUTPUT_DIR}" SOKOBAN_INSTALLER_OUTPUT_DIR)
    set(SOKOBAN_INSTALLER_CONFIG
        "${CMAKE_CURRENT_BINARY_DIR}/generated/Sokoban3D.iss")
    configure_file(
        "${CMAKE_CURRENT_SOURCE_DIR}/packaging/Sokoban3D.iss.in"
        "${SOKOBAN_INSTALLER_CONFIG}"
        @ONLY
    )
    set(SOKOBAN_INSTALLER_ARTIFACT
        "${SOKOBAN_INSTALLER_OUTPUT_DIR}/Sokoban3D-${PROJECT_VERSION}-Windows-x64-Setup.exe")
    add_custom_target(sokoban_installer
        COMMAND "${CMAKE_COMMAND}" --install "${CMAKE_BINARY_DIR}"
            --config Release --component Runtime
            --prefix "${SOKOBAN_INSTALLER_STAGE_DIR}"
        COMMAND "${SOKOBAN_INNO_SETUP_COMPILER}" "${SOKOBAN_INSTALLER_CONFIG}"
        DEPENDS ${SOKOBAN_RUNTIME_SIGN_TARGET}
        VERBATIM
    )
    if(SOKOBAN_SIGN_ARTIFACTS)
        add_custom_target(sokoban_sign_installer
            COMMAND "${CMAKE_COMMAND}"
                "-DSIGNTOOL:FILEPATH=${SOKOBAN_SIGNTOOL_EXECUTABLE}"
                "-DARTIFACT:FILEPATH=${SOKOBAN_INSTALLER_ARTIFACT}"
                "-DTHUMBPRINT:STRING=${SOKOBAN_SIGNING_CERTIFICATE_THUMBPRINT}"
                "-DTIMESTAMP_URL:STRING=${SOKOBAN_SIGNING_TIMESTAMP_URL}"
                -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/SignWindowsArtifact.cmake"
            DEPENDS sokoban_installer
            VERBATIM
        )
    endif()
endif()

set(CPACK_GENERATOR ZIP)
set(CPACK_PACKAGE_NAME "Sokoban3D")
set(CPACK_PACKAGE_VERSION "${PROJECT_VERSION}")
set(CPACK_PACKAGE_VENDOR "${SOKOBAN_APP_PUBLISHER}")
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "Sokoban 3D puzzle game")
set(CPACK_PACKAGE_INSTALL_DIRECTORY "Sokoban 3D")
if(CMAKE_GENERATOR_PLATFORM)
    set(SOKOBAN_PACKAGE_ARCHITECTURE "${CMAKE_GENERATOR_PLATFORM}")
elseif(CMAKE_SYSTEM_PROCESSOR)
    set(SOKOBAN_PACKAGE_ARCHITECTURE "${CMAKE_SYSTEM_PROCESSOR}")
else()
    set(SOKOBAN_PACKAGE_ARCHITECTURE "unknown")
endif()
string(TOLOWER "${SOKOBAN_PACKAGE_ARCHITECTURE}" SOKOBAN_PACKAGE_ARCHITECTURE_LOWER)
if(SOKOBAN_PACKAGE_ARCHITECTURE_LOWER MATCHES "^(amd64|x86_64)$")
    set(SOKOBAN_PACKAGE_ARCHITECTURE "x64")
elseif(SOKOBAN_PACKAGE_ARCHITECTURE_LOWER MATCHES "^(aarch64|arm64)$")
    set(SOKOBAN_PACKAGE_ARCHITECTURE "arm64")
endif()
string(REGEX REPLACE "[^A-Za-z0-9_.-]" "_"
    SOKOBAN_PACKAGE_ARCHITECTURE "${SOKOBAN_PACKAGE_ARCHITECTURE}")
set(CPACK_PACKAGE_FILE_NAME
    "Sokoban3D-${PROJECT_VERSION}-${CMAKE_SYSTEM_NAME}-${SOKOBAN_PACKAGE_ARCHITECTURE}")
set(CPACK_INCLUDE_TOPLEVEL_DIRECTORY OFF)
if(SOKOBAN_INSTALL_EXTERNAL_SYMBOLS)
    # The Runtime ZIP is player-facing. The matching PDB is emitted to a
    # distinct Symbols ZIP for crash reporting and is never bundled with it.
    set(CPACK_ARCHIVE_COMPONENT_INSTALL ON)
    set(CPACK_COMPONENTS_ALL Runtime Symbols)
    set(CPACK_COMPONENT_RUNTIME_DISPLAY_NAME "Sokoban 3D Runtime")
    set(CPACK_COMPONENT_SYMBOLS_DISPLAY_NAME "Sokoban 3D Debug Symbols")
    set(CPACK_COMPONENT_SYMBOLS_DESCRIPTION
        "PDB files for matching crash dumps to the optimized shipping build")
endif()
if(SOKOBAN_DEMO_BUILD)
    # One ZIP with one folder in it. The PDB stays in the build tree.
    set(CPACK_PACKAGE_FILE_NAME "Sokoban 3D Demo")
    set(CPACK_COMPONENTS_ALL Runtime)
    set(CPACK_COMPONENTS_GROUPING ALL_COMPONENTS_IN_ONE)
    set(CPACK_COMPONENT_INCLUDE_TOPLEVEL_DIRECTORY ON)
endif()
include(CPack)
endif()

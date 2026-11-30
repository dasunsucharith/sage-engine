cmake_minimum_required(VERSION 3.24)

project(SAGEEngine
    VERSION 1.7.0
    DESCRIPTION "SAGE — Scriptable AI Game Engine"
    LANGUAGES C CXX
)

# Use modern C++20 across all platforms
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Export compile_commands.json so editors and AI tools understand all C++ symbols
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# ------------------------------------------------------------------------------
# Dependencies (fetched automatically via FetchContent — no manual DLL hunting!)
# ------------------------------------------------------------------------------
include(FetchContent)

# 1. SDL3 (Platform Window, Events, Input, OpenGL Context)
set(SDL_STATIC ON CACHE BOOL "" FORCE)
set(SDL_SHARED OFF CACHE BOOL "" FORCE)
set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
set(SDL_TESTS OFF CACHE BOOL "" FORCE)
set(SDL_EXAMPLES OFF CACHE BOOL "" FORCE)
set(SDL_INSTALL OFF CACHE BOOL "" FORCE)

FetchContent_Declare(
    SDL3
    URL https://github.com/libsdl-org/SDL/archive/refs/tags/release-3.4.20.tar.gz
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
)
FetchContent_MakeAvailable(SDL3)

# 2. Lua 5.4.9 (Embedded Scripting VM — compiled cleanly as a static C library)
FetchContent_Declare(
    lua
    URL https://github.com/lua/lua/archive/refs/tags/v5.4.9.tar.gz
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
)
FetchContent_MakeAvailable(lua)

file(GLOB LUA_ALL_C_SOURCES "${lua_SOURCE_DIR}/*.c")
list(FILTER LUA_ALL_C_SOURCES EXCLUDE REGEX "(lua|luac|onelua|ltests)\\.c$")

add_library(lua_static STATIC ${LUA_ALL_C_SOURCES})
target_include_directories(lua_static PUBLIC "${lua_SOURCE_DIR}")

# 3. sol2 3.5.0 (Modern C++20 <-> Lua Binding Layer, header-only)
FetchContent_Declare(
    sol2
    URL https://github.com/ThePhD/sol2/archive/refs/tags/v3.5.0.tar.gz
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
)
FetchContent_MakeAvailable(sol2)

# 4. nlohmann/json 3.12.0 (Plain-text manifest.json & scenes/*.json parser)
set(JSON_BuildTests OFF CACHE BOOL "" FORCE)
set(JSON_Install OFF CACHE BOOL "" FORCE)
FetchContent_Declare(
    nlohmann_json
    URL https://github.com/nlohmann/json/archive/refs/tags/v3.12.0.tar.gz
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
)
FetchContent_MakeAvailable(nlohmann_json)

# 5. GLM 1.0.3 (3D Vector, Quaternion & Matrix Math, header-only)
set(GLM_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(GLM_BUILD_INSTALL OFF CACHE BOOL "" FORCE)
FetchContent_Declare(
    glm
    URL https://github.com/g-truc/glm/archive/refs/tags/1.0.3.tar.gz
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
)
FetchContent_MakeAvailable(glm)

# 6. cgltf 1.15 (Single-header glTF 2.0 / .glb 3D model parser)
FetchContent_Declare(
    cgltf
    URL https://github.com/jkuhlmann/cgltf/archive/refs/tags/v1.15.tar.gz
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
)
FetchContent_MakeAvailable(cgltf)

# 7. stb (stb_image.h for embedded/external .glb textures)
# stb has no release tags, so pin an exact commit: a moving `master` tarball
# makes builds non-reproducible (two contributors could compile different code).
FetchContent_Declare(
    stb
    URL https://github.com/nothings/stb/archive/6b5799bae8a1fe3792691ef4b72ae26434c3e799.tar.gz
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
)
FetchContent_MakeAvailable(stb)

# 8. Jolt Physics 5.7.0 (Multithreaded AAA 3D Rigid Body Physics Engine)
set(TARGET_UNIT_TESTS OFF CACHE BOOL "" FORCE)
set(TARGET_HELLO_WORLD OFF CACHE BOOL "" FORCE)
set(TARGET_PERFORMANCE_TEST OFF CACHE BOOL "" FORCE)
set(TARGET_SAMPLES OFF CACHE BOOL "" FORCE)
set(TARGET_VIEWER OFF CACHE BOOL "" FORCE)
set(ENABLE_ALL_WARNINGS OFF CACHE BOOL "" FORCE)
set(USE_STATIC_MSVC_RUNTIME_LIBRARY OFF CACHE BOOL "" FORCE)
set(OVERRIDE_CXX_FLAGS OFF CACHE BOOL "" FORCE)
set(INTERPROCEDURAL_OPTIMIZATION OFF CACHE BOOL "" FORCE)
set(GENERATE_DEBUG_SYMBOLS OFF CACHE BOOL "" FORCE)
set(JPH_USE_DX12 OFF CACHE BOOL "" FORCE)

FetchContent_Declare(
    JoltPhysics
    URL https://github.com/jrouwe/JoltPhysics/archive/refs/tags/v5.7.0.tar.gz
    SOURCE_SUBDIR Build
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
)
FetchContent_MakeAvailable(JoltPhysics)
if(MSVC)
    target_compile_options(Jolt PRIVATE /Z7)
endif()

# 9. Dear ImGui 1.92.6 (Live In-Game Viewport HUD & Scene Inspector)
FetchContent_Declare(
    imgui
    URL https://github.com/ocornut/imgui/archive/refs/tags/v1.92.6.tar.gz
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
)
FetchContent_MakeAvailable(imgui)

add_library(imgui_static STATIC
    ${imgui_SOURCE_DIR}/imgui.cpp
    ${imgui_SOURCE_DIR}/imgui_draw.cpp
    ${imgui_SOURCE_DIR}/imgui_tables.cpp
    ${imgui_SOURCE_DIR}/imgui_widgets.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_sdl3.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_opengl3.cpp
)
target_include_directories(imgui_static
    PUBLIC
        ${imgui_SOURCE_DIR}
        ${imgui_SOURCE_DIR}/backends
)
target_link_libraries(imgui_static
    PUBLIC
        SDL3::SDL3-static
)

# 10. miniaudio 0.11.26 (Cross-Platform 3D & Procedural Audio Engine, single header)
FetchContent_Declare(
    miniaudio
    URL https://github.com/mackron/miniaudio/archive/refs/tags/0.11.26.tar.gz
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
)
FetchContent_MakeAvailable(miniaudio)

# 11. FreeType 2.14 (font rasterizer for the game UI; optional compression/PNG support off)
set(FT_DISABLE_ZLIB ON CACHE BOOL "" FORCE)
set(FT_DISABLE_BZIP2 ON CACHE BOOL "" FORCE)
set(FT_DISABLE_PNG ON CACHE BOOL "" FORCE)
set(FT_DISABLE_HARFBUZZ ON CACHE BOOL "" FORCE)
set(FT_DISABLE_BROTLI ON CACHE BOOL "" FORCE)
FetchContent_Declare(
    freetype
    URL https://github.com/freetype/freetype/archive/refs/tags/VER-2-14-3.tar.gz
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
)
FetchContent_MakeAvailable(freetype)
if(NOT TARGET Freetype::Freetype)
    add_library(Freetype::Freetype ALIAS freetype) # The name RmlUi looks for
endif()

# 12. RmlUi 6.3 (MIT): HTML/CSS-like game menus and HUDs (ADR 0004, docs/game_ui.md)
set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
set(RMLUI_SAMPLES OFF CACHE BOOL "" FORCE)
set(RMLUI_FONT_ENGINE "freetype" CACHE STRING "" FORCE)
set(RMLUI_PRECOMPILED_HEADERS OFF CACHE BOOL "" FORCE)
set(RMLUI_LUA_BINDINGS OFF CACHE BOOL "" FORCE)
set(BUILD_TESTING OFF CACHE BOOL "" FORCE)
FetchContent_Declare(
    rmlui
    URL https://github.com/mikke89/RmlUi/archive/refs/tags/6.3.tar.gz
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
)
FetchContent_MakeAvailable(rmlui)

# 13. zstd 1.5.7 (BSD): compresses saved world chunks (ADR 0006, docs/saves.md)
set(ZSTD_BUILD_PROGRAMS OFF CACHE BOOL "" FORCE)
set(ZSTD_BUILD_SHARED OFF CACHE BOOL "" FORCE)
set(ZSTD_BUILD_STATIC ON CACHE BOOL "" FORCE)
set(ZSTD_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(ZSTD_LEGACY_SUPPORT OFF CACHE BOOL "" FORCE)
FetchContent_Declare(
    zstd
    URL https://github.com/facebook/zstd/releases/download/v1.5.7/zstd-1.5.7.tar.gz
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
    SOURCE_SUBDIR build/cmake
)
FetchContent_MakeAvailable(zstd)
# Older zstd CMake files don't export the header folder with the static target.
target_include_directories(libzstd_static INTERFACE $<BUILD_INTERFACE:${zstd_SOURCE_DIR}/lib>)

find_package(OpenGL REQUIRED)

# ------------------------------------------------------------------------------
# Core Engine Library
# ------------------------------------------------------------------------------
add_library(sage_core STATIC
    engine/src/engine.cpp
    engine/src/engine_remote.cpp
    engine/src/remote/log_buffer.cpp
    engine/src/remote/remote_server.cpp
    engine/src/audio/audio_engine.cpp
    engine/src/editor/editor_ui.cpp
    engine/src/physics/physics_world.cpp
    engine/src/platform/input.cpp
    engine/src/platform/window.cpp
    engine/src/renderer/gl_functions.cpp
    engine/src/renderer/gl_renderer.cpp
    engine/src/renderer/gl_shaders.cpp
    engine/src/renderer/gl_model.cpp
    engine/src/renderer/gl_animation.cpp
    engine/src/renderer/gl_voxel.cpp
    engine/src/scripting/lua_engine.cpp
    engine/src/scripting/lua_voxel_api.cpp
    engine/src/scripting/lua_gameui_api.cpp
    engine/src/scripting/lua_i18n_api.cpp
    engine/src/scripting/lua_worlds_api.cpp
    engine/src/ui/game_ui.cpp
    # RmlUi's own SDL3 input and OpenGL 3 render backends (compiled into the engine)
    ${rmlui_SOURCE_DIR}/Backends/RmlUi_Platform_SDL.cpp
    ${rmlui_SOURCE_DIR}/Backends/RmlUi_Renderer_GL3.cpp
    engine/src/world/scene_loader.cpp
    engine/src/world/world.cpp
    engine/src/core/job_system.cpp
    engine/src/core/localization.cpp
    engine/src/core/settings.cpp
    engine/src/platform/input_actions.cpp
    engine/src/voxel/block_registry.cpp
    engine/src/voxel/chunk.cpp
    engine/src/voxel/chunk_mesher.cpp
    engine/src/voxel/voxel_generator.cpp
    engine/src/voxel/voxel_world.cpp
    engine/src/voxel/chunk_store.cpp
    engine/src/voxel/world_saves.cpp
)

target_include_directories(sage_core
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/engine/include
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/engine/src
)

target_include_directories(sage_core
    SYSTEM PRIVATE
        ${rmlui_SOURCE_DIR}/Backends
        ${sol2_SOURCE_DIR}/include
        ${cgltf_SOURCE_DIR}
        ${stb_SOURCE_DIR}
        ${miniaudio_SOURCE_DIR}
)

target_compile_definitions(sage_core
    PRIVATE
        SOL_ALL_SAFETIES_ON=1
        GLM_FORCE_RADIANS
        RMLUI_SDL_VERSION_MAJOR=3
    PUBLIC
        # Single source of truth for the engine version & build type: bump
        # project(VERSION ...) above and every log line, window title, scene
        # export and telemetry file picks it up automatically.
        SAGE_VERSION_STRING="${PROJECT_VERSION}"
        SAGE_BUILD_CONFIG="$<CONFIG>"
)

target_link_libraries(sage_core
    PUBLIC
        nlohmann_json::nlohmann_json # Header-only; used by public headers (settings, input actions)
    PRIVATE
        SDL3::SDL3-static
        OpenGL::GL
        lua_static
        libzstd_static
        glm::glm
        Jolt
        imgui_static
        RmlUi::RmlUi
)

if(WIN32)
    target_link_libraries(sage_core PRIVATE ws2_32) # Winsock: localhost remote-control server (--remote)
endif()

if(MSVC)
    target_compile_options(sage_core PRIVATE /W4 /utf-8 /bigobj)
else()
    target_compile_options(sage_core PRIVATE -Wall -Wextra -Wpedantic)
endif()

# ------------------------------------------------------------------------------
# Main Executable
# ------------------------------------------------------------------------------
add_executable(sage
    engine/src/main.cpp
)

target_link_libraries(sage
    PRIVATE
        sage_core
)

if(MSVC)
    target_compile_options(sage PRIVATE /W4 /utf-8)
else()
    target_compile_options(sage PRIVATE -Wall -Wextra -Wpedantic)
endif()

# ------------------------------------------------------------------------------
# Game executables (docs/packaging.md): the same main.cpp, built to start one game
# directly, without a console window and with the game's icon. Package with
#   python tools/package_game.py shardfall
# ------------------------------------------------------------------------------
function(sage_add_game target game_id title scene icon_ico icon_png)
    add_executable(${target} engine/src/main.cpp)
    target_link_libraries(${target} PRIVATE sage_core)
    target_compile_definitions(${target} PRIVATE
        SAGE_GAME_ID="${game_id}"
        SAGE_GAME_TITLE="${title}"
        SAGE_GAME_SCENE="${scene}"
        SAGE_GAME_ICON="${icon_png}")
    set_target_properties(${target} PROPERTIES OUTPUT_NAME "${title}")
    if(WIN32)
        # Embed the .ico so Explorer, the taskbar and shortcuts show the game's icon.
        set(rc_file "${CMAKE_CURRENT_BINARY_DIR}/${target}_icon.rc")
        file(WRITE "${rc_file}" "1 ICON \"${CMAKE_CURRENT_SOURCE_DIR}/${icon_ico}\"\n")
        target_sources(${target} PRIVATE "${rc_file}")
    endif()
    if(MSVC)
        target_compile_options(${target} PRIVATE /W4 /utf-8)
        # A windowed app: no console, but keep the standard main() entry point.
        target_link_options(${target} PRIVATE /SUBSYSTEM:WINDOWS /ENTRY:mainCRTStartup)
    else()
        target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic)
    endif()
endfunction()

sage_add_game(shardfall shardfall "Shardfall" scenes/shardfall.json
    resources/shardfall/icon/shardfall.ico resources/shardfall/icon/shardfall.png)

# ------------------------------------------------------------------------------
# Automated tests (doctest + CTest). Headless: no window or GPU needed, so they
# also run on CI servers. Build & run:  cmake --build build --target sage_tests
#                                        ctest --test-dir build --output-on-failure
# ------------------------------------------------------------------------------
option(SAGE_BUILD_TESTS "Build the SAGE automated test suite" ON)
if(SAGE_BUILD_TESTS)
    FetchContent_Declare(
        doctest
        URL https://github.com/doctest/doctest/archive/refs/tags/v2.4.11.tar.gz
        DOWNLOAD_EXTRACT_TIMESTAMP TRUE
    )
    FetchContent_GetProperties(doctest)
    if(NOT doctest_POPULATED)
        FetchContent_Populate(doctest) # Header-only: no need to run its own CMake
    endif()

    enable_testing()
    add_executable(sage_tests
        tests/test_main.cpp
        tests/test_world_handles.cpp
        tests/test_render_interpolation.cpp
        tests/test_terrain.cpp
        tests/test_lua_sandbox.cpp
        tests/test_determinism.cpp
        tests/test_voxel_storage.cpp
        tests/test_voxel_mesher.cpp
        tests/test_voxel_world.cpp
        tests/test_input_ticks.cpp
        tests/test_localization.cpp
        tests/test_world_saves.cpp
        tests/test_settings.cpp
        tests/test_input_actions.cpp
        tests/test_lua_settings.cpp
    )
    target_include_directories(sage_tests SYSTEM PRIVATE ${doctest_SOURCE_DIR}) # SYSTEM: no warnings from doctest itself
    target_include_directories(sage_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/tests)
    target_link_libraries(sage_tests PRIVATE sage_core)
    if(MSVC)
        target_compile_options(sage_tests PRIVATE /W4 /utf-8)
    endif()
    add_test(NAME sage_tests COMMAND sage_tests WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR})
endif()

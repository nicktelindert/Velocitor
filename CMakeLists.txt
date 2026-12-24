cmake_minimum_required(VERSION 3.16)
project(TerminalVelocity C CXX)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
# glibc hides the POSIX prototypes without this; Windows (MinGW) exposes
# its equivalents unconditionally. (macOS support was removed.)
if(UNIX)
    add_compile_definitions(_POSIX_C_SOURCE=200809L)
endif()
add_compile_definitions(SDL_DISABLE_OLD_NAMES)
enable_testing()
option(TV_ENABLE_VULKAN_TESTS "Run Vulkan rendering tests with SDL's offscreen driver" OFF)

find_package(PkgConfig REQUIRED)
pkg_check_modules(SDL3 REQUIRED IMPORTED_TARGET sdl3>=3.4.0)
pkg_check_modules(OPENMPT REQUIRED IMPORTED_TARGET libopenmpt)
find_package(PNG REQUIRED)
find_package(Threads REQUIRED)
# The AI UI upscaler: ncnn (BSD-3-Clause, Tencent) runs the Real-ESRGAN
# animevideov3 x2 model once at load time, on Vulkan when available and on
# the CPU otherwise. Built statically so the release archives stay
# self-contained.
include(FetchContent)
FetchContent_Declare(ncnn
    GIT_REPOSITORY https://github.com/Tencent/ncnn.git
    GIT_TAG 20261020
    GIT_SHALLOW TRUE)
set(NCNN_VULKAN ON CACHE BOOL "" FORCE)
set(NCNN_BUILD_TOOLS OFF CACHE BOOL "" FORCE)
set(NCNN_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(NCNN_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(NCNN_BENCHMARK OFF CACHE BOOL "" FORCE)
set(NCNN_SHARED OFF CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(ncnn)
# Runtime BC7 texture compressor/decompressor (MIT / Public Domain, Richard
# Geldreich, Jr.): encodes level terrain tiles directly from RGBA32 surfaces
# in memory into cached single-tile .dds files on first level load.
if(NOT EXISTS "${CMAKE_BINARY_DIR}/_deps/bc7enc-src/bc7enc.c")
    FetchContent_Populate(bc7enc
        QUIET
        GIT_REPOSITORY https://github.com/richgel999/bc7enc.git
        GIT_TAG f66c2e489b07138f2673a2fb3d27c1aa1d565c48
        GIT_SHALLOW TRUE
        SOURCE_DIR "${CMAKE_BINARY_DIR}/_deps/bc7enc-src"
        BINARY_DIR "${CMAKE_BINARY_DIR}/_deps/bc7enc-build")
endif()
set(BC7ENC_SOURCE_DIR "${CMAKE_BINARY_DIR}/_deps/bc7enc-src")
add_library(bc7enc STATIC
    "${BC7ENC_SOURCE_DIR}/bc7enc.c"
    "${BC7ENC_SOURCE_DIR}/bc7decomp.cpp")
target_include_directories(bc7enc PUBLIC "${BC7ENC_SOURCE_DIR}")
if(NOT MSVC)
    target_compile_options(bc7enc PRIVATE -fno-strict-aliasing)
endif()
if(NOT WIN32)
    target_link_libraries(bc7enc PUBLIC m)
endif()
find_program(GLSLANG_VALIDATOR glslangValidator)
if(NOT GLSLANG_VALIDATOR)
    message(FATAL_ERROR "glslangValidator is required to build the Vulkan 3D shaders")
endif()
# libm is a separate library only on Linux/UNIX; on Windows it is part of the
# C runtime and on macOS it needs no explicit link.
if(WIN32)
    set(TV_LIBM "")
else()
    set(TV_LIBM m)
endif()

# Every GLSL shader compiles into a C-string header via glslangValidator (the
# flight pair keeps its historical symbol names).
set(TV_SHADERS flight.vert flight.frag flight_array.frag ao.vert ao.frag ao_composite.frag fog.frag
    particle.frag terrain.vert terrain.frag terrain_array.frag cloud.vert cloud.frag sky.frag
    shadow.vert shadow.frag rt_hybrid.frag rt_composite.frag)
foreach(shader IN LISTS TV_SHADERS)
    string(REPLACE "." "_" symbol "${shader}")
    if(shader STREQUAL "flight.vert")
        set(header_symbol "tv_flight_vertex_shader")
    elseif(shader STREQUAL "flight.frag")
        set(header_symbol "tv_flight_fragment_shader")
    else()
        set(header_symbol "tv_${symbol}_shader")
    endif()
    set(shader_header "${CMAKE_CURRENT_BINARY_DIR}/${symbol}.h")
    add_custom_command(OUTPUT "${shader_header}"
        COMMAND "${GLSLANG_VALIDATOR}" -V --vn "${header_symbol}"
                -o "${shader_header}" "${CMAKE_CURRENT_SOURCE_DIR}/assets/shaders/${shader}"
        DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/assets/shaders/${shader}" VERBATIM)
    list(APPEND FLIGHT_SHADER_HEADERS "${shader_header}")
endforeach()
set(ENGINE_INCLUDE_DIRS
    src/engine/resources src/engine/world src/engine/render src/engine/video src/engine/particle)
set(TV_INCLUDE_DIRS
    src/TV src/TV/gameplay src/TV/campaign src/TV/ui src/TV/audio src/TV/render)
add_library(tvgpu src/engine/render/gpu_scene.c ${FLIGHT_SHADER_HEADERS})
target_include_directories(tvgpu PUBLIC ${ENGINE_INCLUDE_DIRS} PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
target_link_libraries(tvgpu PUBLIC PkgConfig::SDL3)
# The AI 2x upscaler is the only scaling path; the xBRZ per-texture
# enhancement and the FSR1 frame upscale both retired. (ncnn + the
# Real-ESRGAN animevideov3 x2 model) runs once at load time.
add_library(tvtexture src/engine/render/texture_pool.cpp src/engine/render/texture.c src/engine/render/ai_scale.cpp src/engine/render/bc7_cache.cpp src/engine/render/proc_synth.cpp)
target_include_directories(tvtexture PUBLIC ${ENGINE_INCLUDE_DIRS})
target_link_libraries(tvtexture PUBLIC PkgConfig::SDL3 PNG::PNG tvgpu ncnn bc7enc Threads::Threads)
add_library(engine_particles src/engine/particle/particle.c)
target_include_directories(engine_particles PUBLIC src/engine/particle)

add_library(tvdata
    src/engine/resources/pod.c
    src/engine/world/mission.c
    src/engine/resources/model.c
    src/engine/world/objects.c
    src/engine/world/terrain.c
    src/engine/resources/text_resource.c
    src/engine/world/tunnel.c
    src/engine/resources/vox.c
)

target_include_directories(tvdata PUBLIC ${ENGINE_INCLUDE_DIRS})
# terrain.c compares resource names with SDL_strcasecmp.
target_link_libraries(tvdata PUBLIC PkgConfig::SDL3 ${TV_LIBM})
add_library(engine_pickups src/engine/world/pickup.c)
target_include_directories(engine_pickups PUBLIC ${ENGINE_INCLUDE_DIRS})
target_link_libraries(engine_pickups PUBLIC tvdata PkgConfig::SDL3 ${TV_LIBM})
add_library(tvgame src/TV/campaign/campaign.c src/TV/campaign/mods.c src/TV/campaign/scores.c src/TV/gameplay/game_pickup.c src/TV/gameplay/game_combat.c
    src/TV/gameplay/weapon.c src/TV/gameplay/player_collision.c
    src/TV/gameplay/flight.c src/TV/gameplay/savegame.c src/TV/render/terrain_atlas.c src/TV/ui/controls.c src/TV/ui/osk.c)
target_include_directories(tvgame PUBLIC ${TV_INCLUDE_DIRS})
target_link_libraries(tvgame PUBLIC engine_pickups)
target_link_libraries(tvtexture PUBLIC tvdata)
add_executable(ai_scale_probe tools/ai_scale_probe.c)
target_link_libraries(ai_scale_probe PRIVATE tvdata tvtexture PNG::PNG)
# The batch strip layout check against standalone cell upscaling: needs the
# game data and the model, so it is a local tool and never a suite test.
add_executable(atlas_batch_probe tools/atlas_batch_probe.c src/TV/render/terrain_atlas.c)
target_include_directories(atlas_batch_probe PRIVATE ${TV_INCLUDE_DIRS} src/engine/resources)
target_link_libraries(atlas_batch_probe PRIVATE tvdata tvtexture PkgConfig::SDL3 PNG::PNG ${TV_LIBM})
# The AI-vs-original atlas comparison: dumps PNGs and pixel statistics for
# the visual check. Local tool only; never a suite test.
add_executable(atlas_diff_probe tools/atlas_diff_probe.c src/TV/render/terrain_atlas.c)
target_include_directories(atlas_diff_probe PRIVATE ${TV_INCLUDE_DIRS} src/engine/resources)
target_link_libraries(atlas_diff_probe PRIVATE tvdata tvtexture PkgConfig::SDL3 PNG::PNG ${TV_LIBM})
add_executable(hud_atlas tools/hud_atlas.c)
target_link_libraries(hud_atlas PRIVATE PNG::PNG ${TV_LIBM})
add_executable(texture_test tests/texture_test.c)
target_link_libraries(texture_test PRIVATE tvtexture)
add_test(NAME texture_settings COMMAND texture_test)
set_tests_properties(texture_settings PROPERTIES ENVIRONMENT "SDL_VIDEO_DRIVER=dummy")
# The ISO9660 reader and the install flow (bug list feature 2).
add_executable(iso_install_test tests/iso_install_test.c src/TV/install.c src/engine/resources/iso9660.c)
target_include_directories(iso_install_test PRIVATE ${TV_INCLUDE_DIRS} src/engine/resources)
target_link_libraries(iso_install_test PRIVATE PkgConfig::SDL3)
add_test(NAME iso_install COMMAND iso_install_test)
set_tests_properties(iso_install PROPERTIES ENVIRONMENT "SDL_VIDEO_DRIVER=dummy")
add_executable(updater_test tests/updater_test.c src/TV/updater.c)
target_include_directories(updater_test PRIVATE ${TV_INCLUDE_DIRS})
target_link_libraries(updater_test PRIVATE PkgConfig::SDL3)
add_test(NAME updater_test COMMAND updater_test)
# The AI batch strip layout (the last bug): the strip geometry without game
# data or model inference.
add_executable(atlas_layout_test tests/atlas_layout_test.c src/TV/render/terrain_atlas.c)
target_include_directories(atlas_layout_test PRIVATE ${TV_INCLUDE_DIRS} src/engine/resources)
target_link_libraries(atlas_layout_test PRIVATE tvdata tvtexture PkgConfig::SDL3 PNG::PNG ${TV_LIBM})
add_test(NAME atlas_layout COMMAND atlas_layout_test)
set_tests_properties(atlas_layout PROPERTIES ENVIRONMENT "SDL_VIDEO_DRIVER=dummy")

add_executable(tvformat_test tests/tvformat_test.c)
target_link_libraries(tvformat_test PRIVATE tvdata)
add_test(NAME tvformat_test COMMAND tvformat_test)
add_executable(terrain_test tests/terrain_test.c)
target_link_libraries(terrain_test PRIVATE tvdata)
add_test(NAME terrain_test COMMAND terrain_test)
add_executable(model_test tests/model_test.c)
target_link_libraries(model_test PRIVATE tvdata)
add_test(NAME model_test COMMAND model_test)
add_executable(campaign_test tests/campaign_test.c)
target_link_libraries(campaign_test PRIVATE tvgame)
add_test(NAME campaign_test COMMAND campaign_test)
add_executable(savegame_test tests/savegame_test.c src/TV/gameplay/route.c src/TV/gameplay/fighter.c src/TV/gameplay/tank.c src/TV/gameplay/cave.c)
target_link_libraries(savegame_test PRIVATE tvgame PkgConfig::SDL3 ${TV_LIBM})
add_test(NAME savegame_test COMMAND savegame_test)
set_tests_properties(tvformat_test PROPERTIES WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")

add_executable(terrain_viewer src/app/terrain_viewer.c src/TV/render/model_render.c)
target_link_libraries(terrain_viewer PRIVATE tvdata tvgame tvtexture PkgConfig::SDL3 ${TV_LIBM})
target_include_directories(terrain_viewer PRIVATE ${TV_INCLUDE_DIRS})
set(TV_EDITOR_SOURCES
    src/editor/editor_core.c
    src/editor/editor_terrain.c
    src/editor/editor_entities.c
    src/editor/editor_input.c
    src/editor/editor_tunnels.c
    src/editor/editor_ui.c
    src/editor/editor_tex_flow.c
    src/editor/editor_pod_io.c
)
set(VELOCITOR_SOURCES
    src/main.c
    src/app/app.c
    src/TV/game.c
    src/TV/render/texture_warmup.c
    src/TV/install.c
    src/TV/updater.c
    src/engine/resources/iso9660.c
    src/TV/audio/audio.c
    src/TV/gameplay/cave.c
    src/TV/gameplay/enemy_shots.c
    src/TV/gameplay/fighter.c
    src/TV/gameplay/route.c
    src/TV/gameplay/tank.c
    src/TV/gameplay/transition.c
    src/TV/gameplay/tunnel_flight.c
    src/TV/render/cinematic.c
    src/TV/render/effects.c
    src/TV/render/explosion_frames.c
    src/TV/render/flight_view.c
    src/TV/render/model_render.c
    src/TV/render/player_weapon.c
    src/TV/render/render_check.c
    src/TV/render/terrain_atlas.c
    src/TV/ui/frontend.c
    src/TV/ui/frontend_assets.c
    src/TV/ui/frontend_draw.c
    src/TV/ui/credits.c
    src/TV/ui/hud.c
    src/TV/ui/notice.c
    src/engine/video/movie.c
    src/editor/nk_sdl3.c
    ${TV_EDITOR_SOURCES})
add_executable(velocitor ${VELOCITOR_SOURCES})
target_include_directories(velocitor PRIVATE src/app src/editor)
target_link_libraries(velocitor PRIVATE tvgame tvtexture engine_particles PkgConfig::SDL3 PkgConfig::OPENMPT ${TV_LIBM})
add_test(NAME velocitor_release_cli COMMAND "${CMAKE_COMMAND}"
    "-DVELOCITOR=$<TARGET_FILE:velocitor>" -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/release_cli.cmake")
add_executable(velocitor_check ${VELOCITOR_SOURCES})
target_sources(velocitor_check PRIVATE src/TV/gameplay/test_pilot.c src/TV/gameplay/test_pilot_frontend.c src/TV/render/test_recording.c)
target_include_directories(velocitor_check PRIVATE src/app src/editor)
target_compile_definitions(velocitor_check PRIVATE TV_FLIGHT_CHECK)
target_link_libraries(velocitor_check PRIVATE tvgame tvtexture engine_particles PkgConfig::SDL3 PkgConfig::OPENMPT ${TV_LIBM})
if(WIN32)
    # The helper must run while the game and its DLLs are being replaced.
    # Link the archive reader statically and use only system DLLs.
    FetchContent_Declare(miniz
        URL https://codeload.github.com/richgel999/miniz/tar.gz/refs/tags/3.0.2
        URL_HASH SHA256=c4b4c25a4eb81883448ff8924e6dba95c800094a198dc9ce66a292ac2ef8e018)
    function(tv_add_miniz)
        set(CMAKE_POLICY_VERSION_MINIMUM 3.5)
        set(CMAKE_POLICY_DEFAULT_CMP0077 NEW)
        set(BUILD_SHARED_LIBS OFF)
        FetchContent_MakeAvailable(miniz)
        configure_file("${miniz_SOURCE_DIR}/LICENSE" "${CMAKE_BINARY_DIR}/miniz-LICENSE.txt" COPYONLY)
    endfunction()
    tv_add_miniz()
    add_executable(velocitor-update src/TV/update_helper.c)
    target_link_libraries(velocitor-update PRIVATE miniz user32)
    if(MINGW)
        target_link_options(velocitor-update PRIVATE -municode -static)
    endif()
    add_executable(update_helper_test tests/update_helper_test.c src/TV/update_helper.c)
    target_compile_definitions(update_helper_test PRIVATE TV_UPDATE_HELPER_TEST)
    target_link_libraries(update_helper_test PRIVATE miniz)
    add_test(NAME update_helper_test COMMAND update_helper_test)
    foreach(target velocitor velocitor_check updater_test)
        target_link_libraries(${target} PRIVATE winhttp)
        add_dependencies(${target} velocitor-update)
    endforeach()
endif()
add_test(NAME recording_cli COMMAND "${CMAKE_COMMAND}"
    "-DVELOCITOR=$<TARGET_FILE:velocitor_check>" -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/recording_cli.cmake")

add_executable(test_recording_test tests/test_recording_test.c src/TV/audio/audio.c src/TV/render/test_recording.c src/engine/video/movie.c)
target_include_directories(test_recording_test PRIVATE ${TV_INCLUDE_DIRS})
target_link_libraries(test_recording_test PRIVATE tvdata tvtexture PkgConfig::SDL3 PkgConfig::OPENMPT ${TV_LIBM})
add_executable(flight_test tests/flight_test.c)
target_link_libraries(flight_test PRIVATE tvdata tvgame tvtexture PkgConfig::SDL3 ${TV_LIBM})
add_test(NAME flight_test COMMAND flight_test)
add_executable(cave_test tests/cave_test.c src/TV/gameplay/cave.c src/TV/gameplay/fighter.c)
target_include_directories(cave_test PRIVATE ${TV_INCLUDE_DIRS})
target_link_libraries(cave_test PRIVATE tvgame PkgConfig::SDL3 ${TV_LIBM})
add_test(NAME cave_test COMMAND cave_test)
add_executable(gpu_scene_test tests/gpu_scene_test.c)
target_link_libraries(gpu_scene_test PRIVATE tvdata tvgame tvtexture)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND NOT BUILD_SHARED_LIBS)
    target_compile_definitions(gpu_scene_test PRIVATE TV_TEST_GPU_ALLOCATION_FAILURE)
    target_link_options(gpu_scene_test PRIVATE "LINKER:--wrap=SDL_CreateGPUTexture")
endif()
if(TV_ENABLE_VULKAN_TESTS)
    add_test(NAME flight_gpu_depth COMMAND gpu_scene_test)
    set_tests_properties(flight_gpu_depth PROPERTIES ENVIRONMENT "SDL_VIDEO_DRIVER=offscreen")
endif()
add_executable(cinematic_test tests/cinematic_test.c src/TV/render/cinematic.c src/TV/render/model_render.c)
target_link_libraries(cinematic_test PRIVATE tvdata tvgame tvtexture PkgConfig::SDL3 ${TV_LIBM})
add_test(NAME cinematic_test COMMAND cinematic_test)
add_executable(frontend_test tests/frontend_test.c src/TV/ui/frontend.c src/TV/ui/frontend_assets.c src/TV/ui/frontend_draw.c src/TV/ui/credits.c src/TV/ui/hud.c src/TV/gameplay/route.c src/TV/gameplay/test_pilot_frontend.c)
target_link_libraries(frontend_test PRIVATE tvgame tvtexture PkgConfig::SDL3 PNG::PNG ${TV_LIBM})
add_test(NAME frontend_test COMMAND frontend_test)
add_executable(movie_test tests/movie_test.c src/engine/video/movie.c)
target_link_libraries(movie_test PRIVATE tvdata PkgConfig::SDL3 ${TV_LIBM})
add_test(NAME movie_test COMMAND movie_test)
set_tests_properties(movie_test PROPERTIES ENVIRONMENT "SDL_VIDEO_DRIVER=dummy;SDL_AUDIO_DRIVER=dummy")
set_tests_properties(flight_test PROPERTIES ENVIRONMENT "SDL_VIDEO_DRIVER=dummy")
add_executable(fighter_test tests/fighter_test.c src/TV/gameplay/fighter.c)
target_link_libraries(fighter_test PRIVATE tvdata PkgConfig::SDL3 ${TV_LIBM})
add_test(NAME fighter_test COMMAND fighter_test)
add_executable(tank_test tests/tank_test.c src/TV/gameplay/tank.c src/TV/gameplay/fighter.c src/TV/gameplay/cave.c)
target_link_libraries(tank_test PRIVATE tvdata PkgConfig::SDL3 ${TV_LIBM})
add_test(NAME tank_test COMMAND tank_test)
add_executable(weapon_test tests/weapon_test.c src/TV/gameplay/cave.c)
target_link_libraries(weapon_test PRIVATE tvgame PkgConfig::SDL3 ${TV_LIBM})
add_test(NAME weapon_test COMMAND weapon_test)
add_executable(pickup_test tests/pickup_test.c)
target_link_libraries(pickup_test PRIVATE tvgame PkgConfig::SDL3 ${TV_LIBM})
add_test(NAME pickup_test COMMAND pickup_test)
add_executable(engine_pickup_test tests/engine_pickup_test.c)
target_link_libraries(engine_pickup_test PRIVATE engine_pickups)
add_test(NAME engine_pickup_test COMMAND engine_pickup_test)
add_executable(game_combat_test tests/game_combat_test.c)
target_sources(game_combat_test PRIVATE src/TV/gameplay/enemy_shots.c src/TV/gameplay/tank.c
    src/TV/gameplay/fighter.c src/TV/gameplay/cave.c)
target_link_libraries(game_combat_test PRIVATE tvgame)
add_test(NAME game_combat_test COMMAND game_combat_test)
add_executable(effects_test tests/effects_test.c src/TV/render/effects.c
    src/TV/render/explosion_frames.c)
target_link_libraries(effects_test PRIVATE tvdata tvgame tvtexture engine_particles PkgConfig::SDL3 ${TV_LIBM})
add_test(NAME effects_test COMMAND effects_test)
set_tests_properties(effects_test PROPERTIES WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
    ENVIRONMENT "SDL_VIDEO_DRIVER=dummy")
add_executable(route_test tests/route_test.c src/TV/gameplay/route.c)
target_link_libraries(route_test PRIVATE tvdata PkgConfig::SDL3 ${TV_LIBM})
add_test(NAME route_test COMMAND route_test)
add_executable(tunnel_flight_test tests/tunnel_flight_test.c src/TV/gameplay/tunnel_flight.c src/TV/gameplay/transition.c src/TV/gameplay/cave.c src/TV/gameplay/route.c src/TV/gameplay/fighter.c src/TV/render/model_render.c)
target_sources(tunnel_flight_test PRIVATE src/TV/gameplay/test_pilot.c)
target_link_libraries(tunnel_flight_test PRIVATE tvgame tvtexture PkgConfig::SDL3 ${TV_LIBM})
add_test(NAME tunnel_flight_test COMMAND tunnel_flight_test)
set_tests_properties(tunnel_flight_test PROPERTIES ENVIRONMENT "SDL_VIDEO_DRIVER=dummy")
add_executable(hud_test tests/hud_test.c src/TV/gameplay/route.c)
target_link_libraries(hud_test PRIVATE tvgame tvtexture PkgConfig::SDL3 ${TV_LIBM})
add_test(NAME hud_test COMMAND hud_test)
set_tests_properties(hud_test PROPERTIES ENVIRONMENT "SDL_VIDEO_DRIVER=dummy")
add_executable(notice_test tests/notice_test.c)
# notice.c upscales its banners with the AI helper from tvtexture.
target_link_libraries(notice_test PRIVATE tvdata tvtexture PkgConfig::SDL3 ${TV_LIBM})
add_test(NAME notice_test COMMAND notice_test)
# The pixel-exact UI tests keep the original bitmaps (TV_AI_SCALE=0).
set_tests_properties(notice_test PROPERTIES ENVIRONMENT "SDL_VIDEO_DRIVER=dummy;TV_AI_SCALE=0")
add_executable(audio_test tests/audio_test.c)
target_link_libraries(audio_test PRIVATE tvdata PkgConfig::SDL3 PkgConfig::OPENMPT ${TV_LIBM})
add_test(NAME audio_test COMMAND audio_test)

foreach(target flight_test gpu_scene_test cinematic_test fighter_test tank_test
               effects_test route_test notice_test audio_test)
    target_include_directories(${target} PRIVATE ${TV_INCLUDE_DIRS})
endforeach()

add_library(tveditor_test_lib STATIC src/editor/nk_sdl3.c ${TV_EDITOR_SOURCES}
    src/TV/gameplay/route.c src/TV/gameplay/transition.c src/TV/gameplay/fighter.c
    src/TV/gameplay/tunnel_flight.c src/TV/render/model_render.c)
target_include_directories(tveditor_test_lib PUBLIC src/editor)
target_link_libraries(tveditor_test_lib PUBLIC tvgame tvtexture PkgConfig::SDL3 PNG::PNG ${TV_LIBM})

set(TV_EDITOR_TESTS
    editor_core_test
    editor_input_test
    editor_terrain_test
    editor_entities_test
    editor_tunnels_test
    editor_pod_io_test
    editor_tex_flow_test
    editor_ui_test
)
foreach(ed_test IN LISTS TV_EDITOR_TESTS)
    add_executable(${ed_test} tests/${ed_test}.c)
    target_link_libraries(${ed_test} PRIVATE tveditor_test_lib)
    add_test(NAME ${ed_test} COMMAND ${ed_test})
    set_tests_properties(${ed_test} PROPERTIES WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
        ENVIRONMENT "SDL_VIDEO_DRIVER=dummy")
endforeach()

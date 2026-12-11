cmake_minimum_required(VERSION 3.16)
project(TerminalVelocity C CXX)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
if(UNIX AND NOT APPLE)
    # glibc hides the POSIX prototypes without this; Windows (MinGW) and
    # macOS expose their equivalents unconditionally.
    add_compile_definitions(_POSIX_C_SOURCE=200809L)
endif()
add_compile_definitions(SDL_DISABLE_OLD_NAMES)
enable_testing()
option(TV_ENABLE_VULKAN_TESTS "Run Vulkan rendering tests with SDL's offscreen driver" OFF)

find_package(PkgConfig REQUIRED)
pkg_check_modules(SDL3 REQUIRED IMPORTED_TARGET sdl3>=3.4.0)
pkg_check_modules(OPENMPT REQUIRED IMPORTED_TARGET libopenmpt)
find_package(PNG REQUIRED)
# The AI UI upscaler: ncnn (BSD-3-Clause, Tencent) runs the Real-ESRGAN
# animevideov3 x2 model once at load time, on Vulkan when available and on
# the CPU otherwise. Built statically so the release archives stay
# self-contained.
include(FetchContent)
FetchContent_Declare(ncnn
    GIT_REPOSITORY https://github.com/Tencent/ncnn.git
    GIT_TAG 20261020
    GIT_SHALLOW TRUE)
# ncnn's Vulkan compute path needs the Vulkan loader at runtime; on macOS
# that loader (MoltenVK) is not part of the system and the game renders
# through Metal anyway, so the AI upscaler runs on the CPU there.
if(APPLE)
    set(NCNN_VULKAN OFF CACHE BOOL "" FORCE)
else()
    set(NCNN_VULKAN ON CACHE BOOL "" FORCE)
endif()
set(NCNN_BUILD_TOOLS OFF CACHE BOOL "" FORCE)
set(NCNN_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(NCNN_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(NCNN_BENCHMARK OFF CACHE BOOL "" FORCE)
set(NCNN_SHARED OFF CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(ncnn)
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
# flight pair keeps its historical symbol names). On Apple the SPIR-V is also
# cross-compiled to Metal source and wrapped in a C-string header per shader;
# tvgpu then compiles with TV_ENABLE_MSL_SHADERS and prefers MSL at runtime.
set(TV_SHADERS flight.vert flight.frag ao.vert ao.frag ao_composite.frag fog.frag
    easu.frag rcas.frag particle.frag terrain.vert terrain.frag cloud.vert cloud.frag)
find_program(SPIRV_CROSS spirv-cross)
if(APPLE AND SPIRV_CROSS)
    set(TV_MSL_SHADERS ON)
else()
    set(TV_MSL_SHADERS OFF)
endif()
foreach(shader IN LISTS TV_SHADERS)
    string(REPLACE "." "_" symbol "${shader}")
    if(shader STREQUAL "flight.vert")
        set(header_symbol "tv_flight_vertex_shader")
        set(msl_symbol "tv_flight_vertex_shader_msl")
        set(msl_header_name "flight_vertex_msl.h")
    elseif(shader STREQUAL "flight.frag")
        set(header_symbol "tv_flight_fragment_shader")
        set(msl_symbol "tv_flight_fragment_shader_msl")
        set(msl_header_name "flight_fragment_msl.h")
    else()
        set(header_symbol "tv_${symbol}_shader")
        set(msl_symbol "tv_${symbol}_shader_msl")
        set(msl_header_name "${symbol}_msl.h")
    endif()
    set(shader_header "${CMAKE_CURRENT_BINARY_DIR}/${symbol}.h")
    add_custom_command(OUTPUT "${shader_header}"
        COMMAND "${GLSLANG_VALIDATOR}" -V --vn "${header_symbol}"
                -o "${shader_header}" "${CMAKE_CURRENT_SOURCE_DIR}/assets/shaders/${shader}"
        DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/assets/shaders/${shader}" VERBATIM)
    list(APPEND FLIGHT_SHADER_HEADERS "${shader_header}")
    if(TV_MSL_SHADERS)
        set(shader_spirv "${CMAKE_CURRENT_BINARY_DIR}/${symbol}.spv")
        set(shader_msl "${CMAKE_CURRENT_BINARY_DIR}/${symbol}.metal")
        set(msl_header "${CMAKE_CURRENT_BINARY_DIR}/${msl_header_name}")
        add_custom_command(OUTPUT "${msl_header}"
            COMMAND "${GLSLANG_VALIDATOR}" -V -o "${shader_spirv}"
                    "${CMAKE_CURRENT_SOURCE_DIR}/assets/shaders/${shader}"
            COMMAND "${SPIRV_CROSS}" --msl "${shader_spirv}" --output "${shader_msl}"
            COMMAND "${CMAKE_COMMAND}" "-DMSL_IN=${shader_msl}" "-DMSL_OUT=${msl_header}"
                    "-DSYMBOL=${msl_symbol}" -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/msl_header.cmake"
            DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/assets/shaders/${shader}" VERBATIM)
        list(APPEND FLIGHT_SHADER_HEADERS "${msl_header}")
    endif()
endforeach()
set(PHOTEX_INCLUDE_DIRS
    src/photex/resources src/photex/world src/photex/render src/photex/video src/photex/particle)
set(TV_INCLUDE_DIRS
    src/TV src/TV/gameplay src/TV/campaign src/TV/ui src/TV/audio src/TV/render)
add_library(tvgpu src/photex/render/gpu_scene.c ${FLIGHT_SHADER_HEADERS})
target_include_directories(tvgpu PUBLIC ${PHOTEX_INCLUDE_DIRS} PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
target_link_libraries(tvgpu PUBLIC PkgConfig::SDL3)
if(TV_MSL_SHADERS)
    # The Metal C-string headers exist; gpu_scene.c prefers them at runtime.
    target_compile_definitions(tvgpu PRIVATE TV_ENABLE_MSL_SHADERS)
endif()
# The FSR1 frame upscale is the only scaling path; the xBRZ reference
# (GPL-3.0) retired with the per-texture enhancement. The AI UI upscaler
# (ncnn + the Real-ESRGAN animevideov3 x2 model) runs once at load time.
add_library(tvtexture src/photex/render/texture.c src/photex/render/ai_scale.cpp)
target_include_directories(tvtexture PUBLIC ${PHOTEX_INCLUDE_DIRS})
target_link_libraries(tvtexture PUBLIC PkgConfig::SDL3 PNG::PNG tvgpu ncnn)
add_library(photex_particles src/photex/particle/particle.c)
target_include_directories(photex_particles PUBLIC src/photex/particle)

add_library(tvdata
    src/photex/resources/pod.c
    src/photex/world/mission.c
    src/photex/resources/model.c
    src/photex/world/objects.c
    src/photex/world/terrain.c
    src/photex/resources/text_resource.c
    src/photex/world/tunnel.c
    src/photex/resources/vox.c
)

target_include_directories(tvdata PUBLIC ${PHOTEX_INCLUDE_DIRS})
# terrain.c compares resource names with SDL_strcasecmp.
target_link_libraries(tvdata PUBLIC PkgConfig::SDL3 ${TV_LIBM})
add_library(photex_pickups src/photex/world/pickup.c)
target_include_directories(photex_pickups PUBLIC ${PHOTEX_INCLUDE_DIRS})
target_link_libraries(photex_pickups PUBLIC tvdata PkgConfig::SDL3 ${TV_LIBM})
add_library(tvgame src/TV/campaign/campaign.c src/TV/gameplay/game_pickup.c src/TV/gameplay/game_combat.c
    src/TV/gameplay/weapon.c src/TV/gameplay/player_collision.c)
target_include_directories(tvgame PUBLIC ${TV_INCLUDE_DIRS})
target_link_libraries(tvgame PUBLIC photex_pickups)
target_link_libraries(tvtexture PUBLIC tvdata)
add_executable(ai_scale_probe tools/ai_scale_probe.c)
target_link_libraries(ai_scale_probe PRIVATE tvdata tvtexture PNG::PNG)
add_executable(hud_atlas tools/hud_atlas.c)
target_link_libraries(hud_atlas PRIVATE PNG::PNG ${TV_LIBM})
add_executable(texture_test tests/texture_test.c)
target_link_libraries(texture_test PRIVATE tvtexture)
add_test(NAME texture_settings COMMAND texture_test)
set_tests_properties(texture_settings PROPERTIES ENVIRONMENT "SDL_VIDEO_DRIVER=dummy")
# The ISO9660 reader and the install flow (bug list feature 2).
add_executable(iso_install_test tests/iso_install_test.c src/TV/install.c src/photex/resources/iso9660.c)
target_include_directories(iso_install_test PRIVATE ${TV_INCLUDE_DIRS} src/photex/resources)
target_link_libraries(iso_install_test PRIVATE PkgConfig::SDL3)
add_test(NAME iso_install COMMAND iso_install_test)
set_tests_properties(iso_install PROPERTIES ENVIRONMENT "SDL_VIDEO_DRIVER=dummy")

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
if(EXISTS "${CMAKE_SOURCE_DIR}/TV/CDROM.POD" AND EXISTS "${CMAKE_SOURCE_DIR}/TV/STARTUP.POD"
   AND EXISTS "${CMAKE_SOURCE_DIR}/TV/SHARE.VOX")
    add_test(NAME tvformat_real_data COMMAND tvformat_test --real-data)
    set_tests_properties(tvformat_real_data PROPERTIES WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
endif()
set_tests_properties(tvformat_test PROPERTIES WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")

add_executable(terrain_viewer src/app/terrain_viewer.c src/TV/render/model_render.c src/TV/gameplay/flight.c)
target_link_libraries(terrain_viewer PRIVATE tvdata tvtexture PkgConfig::SDL3 ${TV_LIBM})
set(VELOCITOR_SOURCES
    src/main.c
    src/app/app.c
    src/TV/game.c
    src/TV/install.c
    src/photex/resources/iso9660.c
    src/TV/audio/audio.c
    src/TV/gameplay/cave.c
    src/TV/gameplay/enemy_shots.c
    src/TV/gameplay/fighter.c
    src/TV/gameplay/flight.c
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
    src/photex/video/movie.c)
add_executable(velocitor ${VELOCITOR_SOURCES})
target_include_directories(velocitor PRIVATE src/app)
target_link_libraries(velocitor PRIVATE tvgame tvtexture photex_particles PkgConfig::SDL3 PkgConfig::OPENMPT ${TV_LIBM})
add_test(NAME velocitor_release_cli COMMAND "${CMAKE_COMMAND}"
    "-DVELOCITOR=$<TARGET_FILE:velocitor>" -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/release_cli.cmake")
add_executable(velocitor_check ${VELOCITOR_SOURCES})
target_sources(velocitor_check PRIVATE src/TV/gameplay/test_pilot.c src/TV/gameplay/test_pilot_frontend.c src/TV/render/test_recording.c)
target_include_directories(velocitor_check PRIVATE src/app)
target_compile_definitions(velocitor_check PRIVATE TV_FLIGHT_CHECK)
target_link_libraries(velocitor_check PRIVATE tvgame tvtexture photex_particles PkgConfig::SDL3 PkgConfig::OPENMPT ${TV_LIBM})
add_test(NAME recording_cli COMMAND "${CMAKE_COMMAND}"
    "-DVELOCITOR=$<TARGET_FILE:velocitor_check>" -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/recording_cli.cmake")
add_executable(test_recording_test tests/test_recording_test.c src/TV/audio/audio.c src/TV/render/test_recording.c src/photex/video/movie.c)
target_include_directories(test_recording_test PRIVATE ${TV_INCLUDE_DIRS})
target_link_libraries(test_recording_test PRIVATE tvdata tvtexture PkgConfig::SDL3 PkgConfig::OPENMPT ${TV_LIBM})
add_executable(flight_test tests/flight_test.c src/TV/gameplay/flight.c)
target_link_libraries(flight_test PRIVATE tvdata tvtexture PkgConfig::SDL3 ${TV_LIBM})
add_test(NAME flight_test COMMAND flight_test)
add_executable(cave_test tests/cave_test.c src/TV/gameplay/cave.c src/TV/gameplay/fighter.c)
target_include_directories(cave_test PRIVATE ${TV_INCLUDE_DIRS})
target_link_libraries(cave_test PRIVATE tvgame PkgConfig::SDL3 ${TV_LIBM})
add_test(NAME cave_test COMMAND cave_test)
add_executable(gpu_scene_test tests/gpu_scene_test.c src/TV/gameplay/flight.c)
target_link_libraries(gpu_scene_test PRIVATE tvdata tvtexture)
if(TV_ENABLE_VULKAN_TESTS)
    add_test(NAME flight_gpu_depth COMMAND gpu_scene_test)
    set_tests_properties(flight_gpu_depth PROPERTIES ENVIRONMENT "SDL_VIDEO_DRIVER=offscreen")
endif()
add_executable(cinematic_test tests/cinematic_test.c src/TV/render/cinematic.c src/TV/gameplay/flight.c src/TV/render/model_render.c)
target_link_libraries(cinematic_test PRIVATE tvdata tvtexture PkgConfig::SDL3 ${TV_LIBM})
add_test(NAME cinematic_test COMMAND cinematic_test)
add_executable(frontend_test tests/frontend_test.c src/TV/ui/frontend.c src/TV/ui/frontend_assets.c src/TV/ui/frontend_draw.c src/TV/ui/credits.c src/TV/ui/hud.c src/TV/gameplay/route.c src/TV/gameplay/test_pilot_frontend.c)
target_link_libraries(frontend_test PRIVATE tvgame tvtexture PkgConfig::SDL3 PNG::PNG ${TV_LIBM})
add_test(NAME frontend_test COMMAND frontend_test)
add_executable(movie_test tests/movie_test.c src/photex/video/movie.c)
target_link_libraries(movie_test PRIVATE tvdata PkgConfig::SDL3 ${TV_LIBM})
add_test(NAME movie_test COMMAND movie_test)
set_tests_properties(movie_test PROPERTIES ENVIRONMENT "SDL_VIDEO_DRIVER=dummy;SDL_AUDIO_DRIVER=dummy")
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/TV/TVI/ENDG.TVI")
    add_test(NAME movie_real_data COMMAND movie_test --real-data)
    set_tests_properties(movie_real_data PROPERTIES
        WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
        ENVIRONMENT "SDL_VIDEO_DRIVER=dummy;SDL_AUDIO_DRIVER=dummy")
    if(TV_ENABLE_VULKAN_TESTS)
        add_test(NAME movie_vulkan COMMAND movie_test --vulkan)
        set_tests_properties(movie_vulkan PROPERTIES
            WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
            ENVIRONMENT "SDL_VIDEO_DRIVER=offscreen;SDL_AUDIO_DRIVER=dummy")
    endif()
endif()
set_tests_properties(flight_test PROPERTIES ENVIRONMENT "SDL_VIDEO_DRIVER=dummy")
add_executable(fighter_test tests/fighter_test.c src/TV/gameplay/fighter.c)
target_link_libraries(fighter_test PRIVATE tvdata PkgConfig::SDL3 ${TV_LIBM})
add_test(NAME fighter_test COMMAND fighter_test)
add_executable(tank_test tests/tank_test.c src/TV/gameplay/tank.c src/TV/gameplay/fighter.c src/TV/gameplay/cave.c)
target_link_libraries(tank_test PRIVATE tvdata PkgConfig::SDL3 ${TV_LIBM})
add_test(NAME tank_test COMMAND tank_test)
add_executable(weapon_test tests/weapon_test.c)
target_link_libraries(weapon_test PRIVATE tvgame PkgConfig::SDL3 ${TV_LIBM})
add_test(NAME weapon_test COMMAND weapon_test)
add_executable(pickup_test tests/pickup_test.c)
target_link_libraries(pickup_test PRIVATE tvgame PkgConfig::SDL3 ${TV_LIBM})
add_test(NAME pickup_test COMMAND pickup_test)
add_executable(photex_pickup_test tests/photex_pickup_test.c)
target_link_libraries(photex_pickup_test PRIVATE photex_pickups)
add_test(NAME photex_pickup_test COMMAND photex_pickup_test)
add_executable(game_combat_test tests/game_combat_test.c)
target_sources(game_combat_test PRIVATE src/TV/gameplay/enemy_shots.c src/TV/gameplay/tank.c
    src/TV/gameplay/fighter.c src/TV/gameplay/cave.c)
target_link_libraries(game_combat_test PRIVATE tvgame)
add_test(NAME game_combat_test COMMAND game_combat_test)
add_executable(effects_test tests/effects_test.c src/TV/gameplay/flight.c src/TV/render/effects.c
    src/TV/render/explosion_frames.c)
target_link_libraries(effects_test PRIVATE tvdata tvtexture photex_particles PkgConfig::SDL3 ${TV_LIBM})
add_test(NAME effects_test COMMAND effects_test)
set_tests_properties(effects_test PROPERTIES WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
    ENVIRONMENT "SDL_VIDEO_DRIVER=dummy")
if(TV_ENABLE_VULKAN_TESTS)
    add_test(NAME effects_vulkan COMMAND effects_test --vulkan)
    set_tests_properties(effects_vulkan PROPERTIES WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
        ENVIRONMENT "SDL_VIDEO_DRIVER=offscreen")
endif()
add_executable(route_test tests/route_test.c src/TV/gameplay/route.c)
target_link_libraries(route_test PRIVATE tvdata PkgConfig::SDL3 ${TV_LIBM})
add_test(NAME route_test COMMAND route_test)
add_executable(tunnel_flight_test tests/tunnel_flight_test.c src/TV/gameplay/tunnel_flight.c src/TV/gameplay/transition.c src/TV/gameplay/cave.c src/TV/gameplay/flight.c src/TV/gameplay/route.c src/TV/gameplay/fighter.c src/TV/render/model_render.c)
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
if(EXISTS "${CMAKE_SOURCE_DIR}/TV/STARTUP.POD")
    add_test(NAME notice_real_data COMMAND notice_test --real-data)
    set_tests_properties(notice_real_data PROPERTIES
        WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" ENVIRONMENT "SDL_VIDEO_DRIVER=dummy;TV_AI_SCALE=0")
    add_test(NAME audio_real_data COMMAND audio_test --real-data)
    add_test(NAME hud_real_data COMMAND hud_test --real-data)
    set_tests_properties(hud_real_data PROPERTIES
        WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" ENVIRONMENT "SDL_VIDEO_DRIVER=dummy")
    set_tests_properties(audio_real_data PROPERTIES
        WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" ENVIRONMENT "SDL_AUDIO_DRIVER=dummy")
endif()
if(EXISTS "${CMAKE_SOURCE_DIR}/TV/CDROM.POD")
    find_program(TV_FFMPEG ffmpeg)
    if(TV_FFMPEG AND EXISTS "${CMAKE_SOURCE_DIR}/TV/STARTUP.POD")
        add_test(NAME test_recording COMMAND test_recording_test)
        set_tests_properties(test_recording PROPERTIES WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
            ENVIRONMENT "SDL_VIDEO_DRIVER=dummy;SDL_AUDIO_DRIVER=dummy")
        find_program(TV_FFPROBE ffprobe)
        if(TV_FFPROBE)
            add_test(NAME test_recording_format COMMAND "${CMAKE_COMMAND}"
                "-DRECORDER=$<TARGET_FILE:test_recording_test>" "-DFFPROBE=${TV_FFPROBE}" "-DFFMPEG=${TV_FFMPEG}"
                "-DOUTPUT_DIR=${CMAKE_CURRENT_BINARY_DIR}" -P "${CMAKE_SOURCE_DIR}/tests/recording_format.cmake")
            set_tests_properties(test_recording_format PROPERTIES WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
                ENVIRONMENT "SDL_VIDEO_DRIVER=dummy;SDL_AUDIO_DRIVER=dummy")
            add_test(NAME test_recording_format_rgba COMMAND "${CMAKE_COMMAND}"
                "-DRECORDER=$<TARGET_FILE:test_recording_test>" "-DFFPROBE=${TV_FFPROBE}" "-DFFMPEG=${TV_FFMPEG}"
                "-DOUTPUT_DIR=${CMAKE_CURRENT_BINARY_DIR}" -DRGBA_TARGET=ON
                -P "${CMAKE_SOURCE_DIR}/tests/recording_format.cmake")
            set_tests_properties(test_recording_format_rgba PROPERTIES WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
                ENVIRONMENT "SDL_VIDEO_DRIVER=dummy;SDL_AUDIO_DRIVER=dummy")
        endif()
        if(EXISTS "${CMAKE_SOURCE_DIR}/TV/TVI/LVCR.TVI")
            add_test(NAME test_recording_movie COMMAND test_recording_test --movie)
            set_tests_properties(test_recording_movie PROPERTIES WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
                ENVIRONMENT "SDL_VIDEO_DRIVER=dummy;SDL_AUDIO_DRIVER=dummy")
            add_test(NAME test_recording_interactive COMMAND test_recording_test --interactive-movie)
            set_tests_properties(test_recording_interactive PROPERTIES WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
                ENVIRONMENT "SDL_VIDEO_DRIVER=dummy;SDL_AUDIO_DRIVER=dummy")
        endif()
    endif()
    add_test(NAME model_real_data COMMAND model_test --real-data)
    set_tests_properties(model_real_data PROPERTIES WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    add_test(NAME fighter_terrain_real_data COMMAND fighter_test --real-data)
    set_tests_properties(fighter_terrain_real_data PROPERTIES WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    add_test(NAME pickup_real_data COMMAND pickup_test --real-data)
    set_tests_properties(pickup_real_data PROPERTIES WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    add_test(NAME tunnel_flight_real_data COMMAND tunnel_flight_test --real-data)
    add_test(NAME mounted_weapons_real_data COMMAND tank_test --real-data)
    set_tests_properties(mounted_weapons_real_data PROPERTIES WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    set_tests_properties(tunnel_flight_real_data PROPERTIES
        WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" ENVIRONMENT "SDL_VIDEO_DRIVER=dummy")
    add_test(NAME route_real_data COMMAND route_test --real-data)
    set_tests_properties(route_real_data PROPERTIES WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    add_test(NAME cinematic_real_data COMMAND cinematic_test --real-data)
    set_tests_properties(cinematic_real_data PROPERTIES
        WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" ENVIRONMENT "SDL_VIDEO_DRIVER=dummy")
    if(EXISTS "${CMAKE_SOURCE_DIR}/TV/STARTUP.POD")
        if(EXISTS "${CMAKE_SOURCE_DIR}/TV/SHARE.VOX" AND EXISTS "${CMAKE_SOURCE_DIR}/TV/RETAIL1.VOX"
           AND EXISTS "${CMAKE_SOURCE_DIR}/TV/RETAIL2.VOX")
            add_test(NAME campaign_real_data COMMAND campaign_test --real-data)
             set_tests_properties(campaign_real_data PROPERTIES WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
             add_test(NAME campaign_level_compatibility COMMAND "${CMAKE_COMMAND}"
                "-DSOURCE_DIR=${CMAKE_SOURCE_DIR}" "-DVIEWER=$<TARGET_FILE:velocitor_check>"
                -P "${CMAKE_SOURCE_DIR}/tests/campaign_levels.cmake")
            set_tests_properties(campaign_level_compatibility PROPERTIES
                ENVIRONMENT "SDL_VIDEO_DRIVER=dummy;SDL_AUDIO_DRIVER=dummy")
            if(TV_ENABLE_VULKAN_TESTS)
                add_test(NAME campaign_vulkan_compatibility COMMAND "${CMAKE_COMMAND}"
                    "-DSOURCE_DIR=${CMAKE_SOURCE_DIR}" "-DVIEWER=$<TARGET_FILE:velocitor_check>"
                    -P "${CMAKE_SOURCE_DIR}/tests/campaign_levels.cmake")
                set_tests_properties(campaign_vulkan_compatibility PROPERTIES
                    ENVIRONMENT "SDL_VIDEO_DRIVER=offscreen;SDL_AUDIO_DRIVER=dummy")
            endif()
        endif()
        add_test(NAME frontend_real_data COMMAND frontend_test --real-data "${CMAKE_CURRENT_BINARY_DIR}/menu-fullhd.bmp")
        add_test(NAME flight_menu COMMAND velocitor_check --check-menu --test-mode)
        add_test(NAME flight_boss COMMAND velocitor_check --check-boss)
        set_tests_properties(flight_boss PROPERTIES
            WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" TIMEOUT 30
            ENVIRONMENT "SDL_VIDEO_DRIVER=dummy;SDL_AUDIO_DRIVER=dummy")
        if(TV_ENABLE_VULKAN_TESTS)
            add_test(NAME flight_vulkan_boss COMMAND velocitor_check --check-boss)
            set_tests_properties(flight_vulkan_boss PROPERTIES
                WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" TIMEOUT 30
                ENVIRONMENT "SDL_VIDEO_DRIVER=offscreen;SDL_AUDIO_DRIVER=dummy")
        endif()
        if(EXISTS "${CMAKE_SOURCE_DIR}/TV/TVI/ENDG.TVI")
            add_test(NAME flight_ending COMMAND velocitor_check --check-ending)
            set_tests_properties(flight_ending PROPERTIES
                WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" TIMEOUT 30
                ENVIRONMENT "SDL_VIDEO_DRIVER=dummy;SDL_AUDIO_DRIVER=dummy")
            if(TV_ENABLE_VULKAN_TESTS)
                add_test(NAME flight_vulkan_ending COMMAND velocitor_check --check-ending)
                set_tests_properties(flight_vulkan_ending PROPERTIES
                    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" TIMEOUT 30
                    ENVIRONMENT "SDL_VIDEO_DRIVER=offscreen;SDL_AUDIO_DRIVER=dummy")
            endif()
        endif()
        add_test(NAME flight_portal_occlusion COMMAND velocitor_check --check-portals --no-sound)
        add_test(NAME flight_model_occlusion COMMAND velocitor_check --check-models --no-sound)
        set_tests_properties(flight_portal_occlusion flight_model_occlusion PROPERTIES
            WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" ENVIRONMENT "SDL_VIDEO_DRIVER=dummy")
        set_tests_properties(frontend_real_data PROPERTIES
            WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" ENVIRONMENT "SDL_VIDEO_DRIVER=dummy;SDL_AUDIO_DRIVER=dummy;TV_AI_SCALE=0")
        set_tests_properties(flight_menu PROPERTIES
            WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" ENVIRONMENT "SDL_VIDEO_DRIVER=dummy;SDL_AUDIO_DRIVER=dummy")
        add_test(NAME music_real_data COMMAND audio_test --real-data --music)
        set_tests_properties(music_real_data PROPERTIES
            WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" ENVIRONMENT "SDL_AUDIO_DRIVER=dummy")
    endif()
    add_test(NAME terrain_render COMMAND terrain_viewer --check)
    add_test(NAME terrain_render_objects COMMAND terrain_viewer --check --show-objects)
    add_test(NAME flight_render COMMAND velocitor_check --check)
    add_test(NAME flight_render_no_fog COMMAND velocitor_check --check --no-fog)
    add_test(NAME fighter_render COMMAND velocitor_check --check --fighter-ai)
    add_test(NAME fighter_test_mode_render COMMAND velocitor_check --check --fighter-ai --test-mode)
    add_test(NAME tank_render COMMAND velocitor_check --check --tank-ai)
    if(EXISTS "${CMAKE_SOURCE_DIR}/TV/STARTUP.POD")
        add_test(NAME chase_render COMMAND velocitor_check --check --third-person)
        add_test(NAME hud_render COMMAND velocitor_check --check --fighter-ai --third-person --hud)
        add_test(NAME tank_audio_render COMMAND velocitor_check --check --check-audio --tank-ai)
        add_test(NAME flight_default_render COMMAND velocitor_check --check-defaults)
        add_test(NAME flight_test_mode_default_render COMMAND velocitor_check --check-defaults --test-mode)
        add_test(NAME flight_tunnel_entry COMMAND velocitor_check --check-tunnel)
        add_test(NAME flight_smooth_terrain_tunnel COMMAND velocitor_check --smooth-terrain --check-tunnel --no-sound)
        set_tests_properties(flight_smooth_terrain_tunnel PROPERTIES
            WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" TIMEOUT 120
            ENVIRONMENT "SDL_VIDEO_DRIVER=dummy;SDL_AUDIO_DRIVER=dummy")
        add_test(NAME flight_lava_tunnel_entry COMMAND velocitor_check --check-tunnel --level lava.lvl)
        set_tests_properties(flight_lava_tunnel_entry PROPERTIES
            WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" TIMEOUT 30
            ENVIRONMENT "SDL_VIDEO_DRIVER=dummy;SDL_AUDIO_DRIVER=dummy")
        add_test(NAME flight_desert_tunnel_entry COMMAND velocitor_check --check-tunnel --level desert.lvl)
        add_test(NAME flight_desert_tunnel_entry_chase COMMAND velocitor_check --check-tunnel --level desert.lvl --third-person)
        set_tests_properties(flight_desert_tunnel_entry flight_desert_tunnel_entry_chase PROPERTIES
            WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" TIMEOUT 30
            ENVIRONMENT "SDL_VIDEO_DRIVER=dummy;SDL_AUDIO_DRIVER=dummy")
        add_test(NAME flight_tunnel_entry_chase COMMAND velocitor_check --check-tunnel --third-person --test-mode)
        add_test(NAME flight_tunnel_pickups COMMAND velocitor_check --check-pickups --test-mode)
        add_test(NAME flight_tunnel_pickups_chase COMMAND velocitor_check --check-pickups --third-person --test-mode)
        add_test(NAME flight_afterburner COMMAND velocitor_check --check-afterburner --test-mode)
        add_test(NAME flight_afterburner_empty COMMAND velocitor_check --check-afterburner)
        add_test(NAME flight_afterburner_chase COMMAND velocitor_check --check-afterburner --third-person --test-mode)
        add_test(NAME flight_fullhd_render COMMAND velocitor_check --check-widescreen --test-mode
            --output "${CMAKE_CURRENT_BINARY_DIR}/fullhd-software.bmp")
        add_test(NAME flight_fullscreen_render COMMAND velocitor_check --check-fullscreen --test-mode)
        set_tests_properties(flight_fullhd_render flight_fullscreen_render PROPERTIES
            WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
            ENVIRONMENT "SDL_VIDEO_DRIVER=dummy;SDL_AUDIO_DRIVER=dummy")
        if(TV_ENABLE_VULKAN_TESTS)
            add_test(NAME frontend_vulkan COMMAND frontend_test --vulkan "${CMAKE_CURRENT_BINARY_DIR}/menu-vulkan.bmp")
            add_test(NAME flight_vulkan_menu COMMAND velocitor_check --check-menu --test-mode)
            add_test(NAME flight_vulkan_portal_occlusion COMMAND velocitor_check --check-portals --no-sound)
            add_test(NAME flight_vulkan_model_occlusion COMMAND velocitor_check --check-models --no-sound)
            foreach(level artic alien lava desert)
                add_test(NAME flight_vulkan_terrain_buffer_${level}
                    COMMAND velocitor_check --check-terrain-buffer --level ${level}.lvl --no-sound)
                set_tests_properties(flight_vulkan_terrain_buffer_${level} PROPERTIES
                    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" TIMEOUT 120
                    ENVIRONMENT "SDL_VIDEO_DRIVER=offscreen;SDL_AUDIO_DRIVER=dummy")
            endforeach()
            add_test(NAME flight_vulkan_terrain_buffer_portals
                COMMAND velocitor_check --check-portals --check-terrain-buffer --no-sound)
            add_test(NAME flight_vulkan_terrain_buffer_models
                COMMAND velocitor_check --check-models --check-terrain-buffer --no-sound)
            set_tests_properties(flight_vulkan_terrain_buffer_portals flight_vulkan_terrain_buffer_models PROPERTIES
                WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" TIMEOUT 120
                ENVIRONMENT "SDL_VIDEO_DRIVER=offscreen;SDL_AUDIO_DRIVER=dummy")
            add_test(NAME flight_vulkan_smooth_portal_occlusion COMMAND velocitor_check --smooth-terrain --check-portals --no-sound)
            add_test(NAME flight_vulkan_smooth_model_occlusion COMMAND velocitor_check --smooth-terrain --check-models --no-sound)
            set_tests_properties(flight_vulkan_smooth_portal_occlusion flight_vulkan_smooth_model_occlusion PROPERTIES
                WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" TIMEOUT 120
                ENVIRONMENT "SDL_VIDEO_DRIVER=offscreen;SDL_AUDIO_DRIVER=dummy")
            add_test(NAME flight_vulkan_alien_model_occlusion COMMAND velocitor_check --check-models --level alien.lvl --no-sound)
            set_tests_properties(flight_vulkan_alien_model_occlusion PROPERTIES
                WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" TIMEOUT 30
                ENVIRONMENT "SDL_VIDEO_DRIVER=offscreen;SDL_AUDIO_DRIVER=dummy")
            set_tests_properties(flight_vulkan_portal_occlusion flight_vulkan_model_occlusion PROPERTIES
                WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" ENVIRONMENT "SDL_VIDEO_DRIVER=offscreen")
            set_tests_properties(frontend_vulkan PROPERTIES
                WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" ENVIRONMENT "SDL_VIDEO_DRIVER=offscreen;SDL_AUDIO_DRIVER=dummy;TV_AI_SCALE=0")
            set_tests_properties(flight_vulkan_menu PROPERTIES
                WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" ENVIRONMENT "SDL_VIDEO_DRIVER=offscreen;SDL_AUDIO_DRIVER=dummy")
            add_test(NAME cinematic_vulkan_models COMMAND cinematic_test --vulkan)
            set_tests_properties(cinematic_vulkan_models PROPERTIES
                WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" ENVIRONMENT "SDL_VIDEO_DRIVER=offscreen")
            add_test(NAME flight_vulkan_cinematics COMMAND velocitor_check --check-cinematics --test-mode --no-sound)
            set_tests_properties(flight_vulkan_cinematics PROPERTIES
                WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" ENVIRONMENT "SDL_VIDEO_DRIVER=offscreen;SDL_AUDIO_DRIVER=dummy")
            add_test(NAME tunnel_vulkan_occlusion COMMAND tunnel_flight_test --vulkan-occlusion)
            set_tests_properties(tunnel_vulkan_occlusion PROPERTIES
                WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" ENVIRONMENT "SDL_VIDEO_DRIVER=offscreen")
            add_test(NAME flight_vulkan_fullhd_render COMMAND velocitor_check --check-widescreen --test-mode
                --output "${CMAKE_CURRENT_BINARY_DIR}/fullhd-vulkan.bmp")
            add_test(NAME flight_vulkan_render COMMAND velocitor_check --check-defaults --test-mode)
            add_test(NAME flight_vulkan_tunnel_pickups COMMAND velocitor_check --check-pickups --test-mode)
            add_test(NAME flight_vulkan_smooth_terrain_tunnel COMMAND velocitor_check --smooth-terrain --check-tunnel --no-sound)
            set_tests_properties(flight_vulkan_smooth_terrain_tunnel PROPERTIES
                WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" TIMEOUT 120
                ENVIRONMENT "SDL_VIDEO_DRIVER=offscreen;SDL_AUDIO_DRIVER=dummy")
            add_test(NAME flight_vulkan_lava_tunnel_entry COMMAND velocitor_check --check-tunnel --level lava.lvl)
            set_tests_properties(flight_vulkan_lava_tunnel_entry PROPERTIES
                WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" TIMEOUT 30
                ENVIRONMENT "SDL_VIDEO_DRIVER=offscreen;SDL_AUDIO_DRIVER=dummy")
            add_test(NAME flight_vulkan_desert_tunnel_entry COMMAND velocitor_check --check-tunnel --level desert.lvl)
            add_test(NAME flight_vulkan_desert_tunnel_entry_chase COMMAND velocitor_check --check-tunnel --level desert.lvl --third-person)
            set_tests_properties(flight_vulkan_desert_tunnel_entry flight_vulkan_desert_tunnel_entry_chase PROPERTIES
                WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" TIMEOUT 30
                ENVIRONMENT "SDL_VIDEO_DRIVER=offscreen;SDL_AUDIO_DRIVER=dummy")
            add_test(NAME flight_vulkan_afterburner COMMAND velocitor_check --check-afterburner --test-mode)
            set_tests_properties(flight_vulkan_render flight_vulkan_tunnel_pickups flight_vulkan_afterburner flight_vulkan_fullhd_render PROPERTIES
                WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
                ENVIRONMENT "SDL_VIDEO_DRIVER=offscreen;SDL_AUDIO_DRIVER=dummy")
        endif()
        add_test(NAME flight_cinematics COMMAND velocitor_check --check-cinematics --test-mode --no-sound)
        set_tests_properties(flight_cinematics PROPERTIES
            WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" ENVIRONMENT "SDL_VIDEO_DRIVER=dummy;SDL_AUDIO_DRIVER=dummy")
        set_tests_properties(flight_tunnel_entry flight_tunnel_entry_chase flight_tunnel_pickups flight_tunnel_pickups_chase flight_afterburner flight_afterburner_empty flight_afterburner_chase PROPERTIES
            WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" ENVIRONMENT "SDL_VIDEO_DRIVER=dummy;SDL_AUDIO_DRIVER=dummy")
        set_tests_properties(flight_default_render flight_test_mode_default_render PROPERTIES
            WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" ENVIRONMENT "SDL_VIDEO_DRIVER=dummy;SDL_AUDIO_DRIVER=dummy")
        set_tests_properties(flight_test_mode_default_render PROPERTIES
            PASS_REGULAR_EXPRESSION "Renderer: software \\(software\\)")
        set_tests_properties(tank_audio_render PROPERTIES
            WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" ENVIRONMENT "SDL_VIDEO_DRIVER=dummy;SDL_AUDIO_DRIVER=dummy")
        set_tests_properties(chase_render PROPERTIES
            WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" ENVIRONMENT "SDL_VIDEO_DRIVER=dummy")
        set_tests_properties(hud_render PROPERTIES
            WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" ENVIRONMENT "SDL_VIDEO_DRIVER=dummy")
    endif()
    set_tests_properties(flight_render PROPERTIES
        WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" ENVIRONMENT "SDL_VIDEO_DRIVER=dummy")
    set_tests_properties(flight_render_no_fog PROPERTIES
        WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" ENVIRONMENT "SDL_VIDEO_DRIVER=dummy")
    set_tests_properties(fighter_render PROPERTIES
        WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" ENVIRONMENT "SDL_VIDEO_DRIVER=dummy")
    set_tests_properties(fighter_test_mode_render PROPERTIES
        WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" ENVIRONMENT "SDL_VIDEO_DRIVER=dummy")
    set_tests_properties(tank_render PROPERTIES
        WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" ENVIRONMENT "SDL_VIDEO_DRIVER=dummy")
    set_tests_properties(terrain_render PROPERTIES
        WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
        ENVIRONMENT "SDL_VIDEO_DRIVER=dummy")
    set_tests_properties(terrain_render_objects PROPERTIES
        WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
        ENVIRONMENT "SDL_VIDEO_DRIVER=dummy")
endif()

foreach(target terrain_viewer flight_test gpu_scene_test cinematic_test fighter_test tank_test
               effects_test route_test notice_test audio_test)
    target_include_directories(${target} PRIVATE ${TV_INCLUDE_DIRS})
endforeach()

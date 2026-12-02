cmake_minimum_required(VERSION 3.16)
project(TerminalVelocity C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
add_compile_definitions(_POSIX_C_SOURCE=200809L)
add_compile_definitions(SDL_DISABLE_OLD_NAMES)
enable_testing()
option(TV_ENABLE_VULKAN_TESTS "Run Vulkan rendering tests with SDL's offscreen driver" OFF)

find_package(PkgConfig REQUIRED)
pkg_check_modules(SDL3 REQUIRED IMPORTED_TARGET sdl3>=3.4.0)
pkg_check_modules(OPENMPT REQUIRED IMPORTED_TARGET libopenmpt)
find_package(Vulkan REQUIRED)
find_package(PNG REQUIRED)
find_program(GLSLANG_VALIDATOR glslangValidator)
if(NOT GLSLANG_VALIDATOR)
    message(FATAL_ERROR "glslangValidator is required to build the Vulkan 3D shaders")
endif()
foreach(stage vert frag)
    if(stage STREQUAL "vert")
        set(shader_name vertex)
    else()
        set(shader_name fragment)
    endif()
    set(shader_header "${CMAKE_CURRENT_BINARY_DIR}/flight_${shader_name}.h")
    add_custom_command(OUTPUT "${shader_header}"
        COMMAND "${GLSLANG_VALIDATOR}" -V --vn "tv_flight_${shader_name}_shader"
                -o "${shader_header}" "${CMAKE_CURRENT_SOURCE_DIR}/assets/shaders/flight.${stage}"
        DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/assets/shaders/flight.${stage}" VERBATIM)
    list(APPEND FLIGHT_SHADER_HEADERS "${shader_header}")
endforeach()
foreach(shader ao.vert ao.frag ao_composite.frag fog.frag)
    string(REPLACE "." "_" symbol "${shader}")
    set(shader_header "${CMAKE_CURRENT_BINARY_DIR}/${symbol}.h")
    add_custom_command(OUTPUT "${shader_header}"
        COMMAND "${GLSLANG_VALIDATOR}" -V --vn "tv_${symbol}_shader"
                -o "${shader_header}" "${CMAKE_CURRENT_SOURCE_DIR}/assets/shaders/${shader}"
        DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/assets/shaders/${shader}" VERBATIM)
    list(APPEND FLIGHT_SHADER_HEADERS "${shader_header}")
endforeach()
add_library(tvgpu src/gpu_scene.c ${FLIGHT_SHADER_HEADERS})
target_include_directories(tvgpu PUBLIC src PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
target_link_libraries(tvgpu PUBLIC PkgConfig::SDL3)
foreach(artwork velocitor-title.png velocitor-menu.png)
    configure_file("${CMAKE_CURRENT_SOURCE_DIR}/assets/${artwork}"
                   "${CMAKE_CURRENT_BINARY_DIR}/assets/${artwork}" COPYONLY)
endforeach()
add_library(tvtexture src/texture.c)
target_include_directories(tvtexture PUBLIC src)
target_link_libraries(tvtexture PUBLIC PkgConfig::SDL3 Vulkan::Vulkan PNG::PNG tvgpu)

add_library(tvdata
    src/pod.c
    src/mission.c
    src/model.c
    src/objects.c
    src/terrain.c
    src/text_resource.c
    src/tunnel.c
    src/vox.c
    src/campaign.c
)

target_include_directories(tvdata PUBLIC src)
target_link_libraries(tvdata PUBLIC m)
target_link_libraries(tvtexture PUBLIC tvdata)
add_executable(texture_test tests/texture_test.c)
target_link_libraries(texture_test PRIVATE tvtexture)
add_executable(terrain_texture_test tests/terrain_texture_test.c)
target_link_libraries(terrain_texture_test PRIVATE tvtexture)
add_test(NAME terrain_procedural COMMAND terrain_texture_test)
add_executable(texture_ai_fixture tests/texture_ai_fixture.c)
target_link_libraries(texture_ai_fixture PRIVATE PNG::PNG)
add_executable(texture_ai_probe EXCLUDE_FROM_ALL tests/texture_ai_probe.c)
target_link_libraries(texture_ai_probe PRIVATE tvtexture)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    add_executable(texture_ai_profile EXCLUDE_FROM_ALL tests/texture_ai_profile.c)
endif()
add_test(NAME texture_settings COMMAND texture_test)
set_tests_properties(texture_settings PROPERTIES ENVIRONMENT "SDL_VIDEO_DRIVER=dummy")
if(TV_ENABLE_VULKAN_TESTS)
    add_test(NAME texture_vulkan_ai COMMAND texture_test --vulkan $<TARGET_FILE:texture_ai_fixture>)
    set_tests_properties(texture_vulkan_ai PROPERTIES ENVIRONMENT "SDL_VIDEO_DRIVER=dummy" SKIP_RETURN_CODE 77)
endif()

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
target_link_libraries(campaign_test PRIVATE tvdata)
add_test(NAME campaign_test COMMAND campaign_test)
if(EXISTS "${CMAKE_SOURCE_DIR}/TV/CDROM.POD" AND EXISTS "${CMAKE_SOURCE_DIR}/TV/STARTUP.POD"
   AND EXISTS "${CMAKE_SOURCE_DIR}/TV/SHARE.VOX")
    add_test(NAME tvformat_real_data COMMAND tvformat_test --real-data)
    set_tests_properties(tvformat_real_data PROPERTIES WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    if(EXISTS "${CMAKE_SOURCE_DIR}/TV/RETAIL1.VOX" AND EXISTS "${CMAKE_SOURCE_DIR}/TV/RETAIL2.VOX")
        add_test(NAME terrain_procedural_campaign COMMAND terrain_texture_test --real-data)
        set_tests_properties(terrain_procedural_campaign PROPERTIES WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    endif()
endif()
set_tests_properties(tvformat_test PROPERTIES WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")

add_executable(terrain_viewer src/terrain_viewer.c src/model_render.c src/flight.c)
target_link_libraries(terrain_viewer PRIVATE tvdata tvtexture PkgConfig::SDL3 m)
set(FLIGHT_VIEWER_SOURCES src/flight_viewer.c src/frontend.c src/movie.c src/model_render.c src/flight.c src/cinematic.c src/fighter.c src/tank.c src/hud.c src/audio.c src/weapon.c src/effects.c src/route.c src/notice.c src/tunnel_flight.c src/pickup.c)
add_executable(flight_viewer ${FLIGHT_VIEWER_SOURCES})
target_link_libraries(flight_viewer PRIVATE tvdata tvtexture PkgConfig::SDL3 PkgConfig::OPENMPT m)
add_executable(flight_viewer_check ${FLIGHT_VIEWER_SOURCES})
target_compile_definitions(flight_viewer_check PRIVATE TV_FLIGHT_CHECK)
target_link_libraries(flight_viewer_check PRIVATE tvdata tvtexture PkgConfig::SDL3 PkgConfig::OPENMPT m)
add_executable(flight_test tests/flight_test.c src/flight.c)
target_link_libraries(flight_test PRIVATE tvdata tvtexture PkgConfig::SDL3 m)
add_test(NAME flight_test COMMAND flight_test)
add_executable(gpu_scene_test tests/gpu_scene_test.c src/flight.c)
target_link_libraries(gpu_scene_test PRIVATE tvdata tvtexture)
if(TV_ENABLE_VULKAN_TESTS)
    add_test(NAME flight_gpu_depth COMMAND gpu_scene_test)
    set_tests_properties(flight_gpu_depth PROPERTIES ENVIRONMENT "SDL_VIDEO_DRIVER=offscreen")
endif()
add_executable(cinematic_test tests/cinematic_test.c src/cinematic.c src/flight.c src/model_render.c)
target_link_libraries(cinematic_test PRIVATE tvdata tvtexture PkgConfig::SDL3 m)
add_test(NAME cinematic_test COMMAND cinematic_test)
add_executable(frontend_test tests/frontend_test.c src/frontend.c src/hud.c src/route.c)
target_link_libraries(frontend_test PRIVATE tvdata PkgConfig::SDL3 PNG::PNG m)
add_test(NAME frontend_test COMMAND frontend_test)
add_executable(movie_test tests/movie_test.c src/movie.c)
target_link_libraries(movie_test PRIVATE tvdata PkgConfig::SDL3 m)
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
add_executable(fighter_test tests/fighter_test.c src/fighter.c)
target_link_libraries(fighter_test PRIVATE tvdata PkgConfig::SDL3 m)
add_test(NAME fighter_test COMMAND fighter_test)
add_executable(tank_test tests/tank_test.c src/tank.c src/fighter.c)
target_link_libraries(tank_test PRIVATE tvdata PkgConfig::SDL3 m)
add_test(NAME tank_test COMMAND tank_test)
add_executable(weapon_test tests/weapon_test.c src/weapon.c)
target_link_libraries(weapon_test PRIVATE tvdata PkgConfig::SDL3 m)
add_test(NAME weapon_test COMMAND weapon_test)
add_executable(pickup_test tests/pickup_test.c src/pickup.c)
target_link_libraries(pickup_test PRIVATE tvdata PkgConfig::SDL3 m)
add_test(NAME pickup_test COMMAND pickup_test)
add_executable(effects_test tests/effects_test.c src/flight.c)
target_link_libraries(effects_test PRIVATE tvdata tvtexture PkgConfig::SDL3 m)
add_test(NAME effects_test COMMAND effects_test)
set_tests_properties(effects_test PROPERTIES ENVIRONMENT "SDL_VIDEO_DRIVER=dummy")
add_executable(route_test tests/route_test.c src/route.c)
target_link_libraries(route_test PRIVATE tvdata PkgConfig::SDL3 m)
add_test(NAME route_test COMMAND route_test)
add_executable(tunnel_flight_test tests/tunnel_flight_test.c src/tunnel_flight.c src/flight.c src/route.c src/fighter.c src/weapon.c src/model_render.c)
target_link_libraries(tunnel_flight_test PRIVATE tvdata tvtexture PkgConfig::SDL3 m)
add_test(NAME tunnel_flight_test COMMAND tunnel_flight_test)
set_tests_properties(tunnel_flight_test PROPERTIES ENVIRONMENT "SDL_VIDEO_DRIVER=dummy")
add_executable(hud_test tests/hud_test.c src/route.c)
target_link_libraries(hud_test PRIVATE tvdata PkgConfig::SDL3 m)
add_test(NAME hud_test COMMAND hud_test)
set_tests_properties(hud_test PROPERTIES ENVIRONMENT "SDL_VIDEO_DRIVER=dummy")
add_executable(notice_test tests/notice_test.c)
target_link_libraries(notice_test PRIVATE tvdata PkgConfig::SDL3 m)
add_test(NAME notice_test COMMAND notice_test)
set_tests_properties(notice_test PROPERTIES ENVIRONMENT "SDL_VIDEO_DRIVER=dummy")
add_executable(audio_test tests/audio_test.c)
target_link_libraries(audio_test PRIVATE tvdata PkgConfig::SDL3 PkgConfig::OPENMPT m)
add_test(NAME audio_test COMMAND audio_test)
if(EXISTS "${CMAKE_SOURCE_DIR}/TV/STARTUP.POD")
    add_test(NAME notice_real_data COMMAND notice_test --real-data)
    set_tests_properties(notice_real_data PROPERTIES
        WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" ENVIRONMENT "SDL_VIDEO_DRIVER=dummy")
    add_test(NAME audio_real_data COMMAND audio_test --real-data)
    add_test(NAME hud_real_data COMMAND hud_test --real-data)
    set_tests_properties(hud_real_data PROPERTIES
        WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" ENVIRONMENT "SDL_VIDEO_DRIVER=dummy")
    set_tests_properties(audio_real_data PROPERTIES
        WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" ENVIRONMENT "SDL_AUDIO_DRIVER=dummy")
endif()
if(EXISTS "${CMAKE_SOURCE_DIR}/TV/CDROM.POD")
    add_test(NAME model_real_data COMMAND model_test --real-data)
    set_tests_properties(model_real_data PROPERTIES WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    add_test(NAME pickup_real_data COMMAND pickup_test --real-data)
    set_tests_properties(pickup_real_data PROPERTIES WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    add_test(NAME tunnel_flight_real_data COMMAND tunnel_flight_test --real-data)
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
                "-DSOURCE_DIR=${CMAKE_SOURCE_DIR}" "-DVIEWER=$<TARGET_FILE:flight_viewer_check>"
                -P "${CMAKE_SOURCE_DIR}/tests/campaign_levels.cmake")
            set_tests_properties(campaign_level_compatibility PROPERTIES
                ENVIRONMENT "SDL_VIDEO_DRIVER=dummy;SDL_AUDIO_DRIVER=dummy")
            if(TV_ENABLE_VULKAN_TESTS)
                add_test(NAME campaign_vulkan_compatibility COMMAND "${CMAKE_COMMAND}"
                    "-DSOURCE_DIR=${CMAKE_SOURCE_DIR}" "-DVIEWER=$<TARGET_FILE:flight_viewer_check>"
                    -P "${CMAKE_SOURCE_DIR}/tests/campaign_levels.cmake")
                set_tests_properties(campaign_vulkan_compatibility PROPERTIES
                    ENVIRONMENT "SDL_VIDEO_DRIVER=offscreen;SDL_AUDIO_DRIVER=dummy")
            endif()
        endif()
        add_test(NAME frontend_real_data COMMAND frontend_test --real-data "${CMAKE_CURRENT_BINARY_DIR}/menu-fullhd.bmp")
        add_test(NAME flight_menu COMMAND flight_viewer_check --check-menu --test-mode)
        if(EXISTS "${CMAKE_SOURCE_DIR}/TV/TVI/ENDG.TVI")
            add_test(NAME flight_ending COMMAND flight_viewer_check --check-ending)
            set_tests_properties(flight_ending PROPERTIES
                WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" TIMEOUT 30
                ENVIRONMENT "SDL_VIDEO_DRIVER=dummy;SDL_AUDIO_DRIVER=dummy")
            if(TV_ENABLE_VULKAN_TESTS)
                add_test(NAME flight_vulkan_ending COMMAND flight_viewer_check --check-ending)
                set_tests_properties(flight_vulkan_ending PROPERTIES
                    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" TIMEOUT 30
                    ENVIRONMENT "SDL_VIDEO_DRIVER=offscreen;SDL_AUDIO_DRIVER=dummy")
            endif()
        endif()
        add_test(NAME flight_portal_occlusion COMMAND flight_viewer_check --check-portals --no-sound)
        add_test(NAME flight_model_occlusion COMMAND flight_viewer_check --check-models --no-sound)
        set_tests_properties(flight_portal_occlusion flight_model_occlusion PROPERTIES
            WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" ENVIRONMENT "SDL_VIDEO_DRIVER=dummy")
        set_tests_properties(frontend_real_data flight_menu PROPERTIES
            WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" ENVIRONMENT "SDL_VIDEO_DRIVER=dummy;SDL_AUDIO_DRIVER=dummy")
        add_test(NAME effects_real_data COMMAND effects_test --real-data)
        set_tests_properties(effects_real_data PROPERTIES
            WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" ENVIRONMENT "SDL_VIDEO_DRIVER=dummy")
        add_test(NAME music_real_data COMMAND audio_test --real-data --music)
        set_tests_properties(music_real_data PROPERTIES
            WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" ENVIRONMENT "SDL_AUDIO_DRIVER=dummy")
    endif()
    add_test(NAME terrain_render COMMAND terrain_viewer --check)
    add_test(NAME terrain_render_objects COMMAND terrain_viewer --check --show-objects)
    add_test(NAME flight_render COMMAND flight_viewer_check --check)
    add_test(NAME flight_render_no_fog COMMAND flight_viewer_check --check --no-fog)
    add_test(NAME fighter_render COMMAND flight_viewer_check --check --fighter-ai)
    add_test(NAME fighter_test_mode_render COMMAND flight_viewer_check --check --fighter-ai --test-mode)
    add_test(NAME tank_render COMMAND flight_viewer_check --check --tank-ai)
    if(EXISTS "${CMAKE_SOURCE_DIR}/TV/STARTUP.POD")
        add_test(NAME chase_render COMMAND flight_viewer_check --check --third-person)
        add_test(NAME hud_render COMMAND flight_viewer_check --check --fighter-ai --third-person --hud)
        add_test(NAME tank_audio_render COMMAND flight_viewer_check --check --check-audio --tank-ai)
        add_test(NAME flight_default_render COMMAND flight_viewer_check --check-defaults)
        add_test(NAME flight_test_mode_default_render COMMAND flight_viewer_check --check-defaults --test-mode)
        add_test(NAME flight_tunnel_entry COMMAND flight_viewer_check --check-tunnel)
        add_test(NAME flight_tunnel_entry_chase COMMAND flight_viewer_check --check-tunnel --third-person --test-mode)
        add_test(NAME flight_tunnel_pickups COMMAND flight_viewer_check --check-pickups --test-mode)
        add_test(NAME flight_tunnel_pickups_chase COMMAND flight_viewer_check --check-pickups --third-person --test-mode)
        add_test(NAME flight_afterburner COMMAND flight_viewer_check --check-afterburner --test-mode)
        add_test(NAME flight_afterburner_empty COMMAND flight_viewer_check --check-afterburner)
        add_test(NAME flight_afterburner_chase COMMAND flight_viewer_check --check-afterburner --third-person --test-mode)
        add_test(NAME flight_fullhd_render COMMAND flight_viewer_check --check-widescreen --test-mode
            --output "${CMAKE_CURRENT_BINARY_DIR}/fullhd-software.bmp")
        add_test(NAME flight_fullscreen_render COMMAND flight_viewer_check --check-fullscreen --test-mode)
        set_tests_properties(flight_fullhd_render flight_fullscreen_render PROPERTIES
            WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
            ENVIRONMENT "SDL_VIDEO_DRIVER=dummy;SDL_AUDIO_DRIVER=dummy")
        if(TV_ENABLE_VULKAN_TESTS)
            add_test(NAME flight_vulkan_enhanced_textures
                COMMAND "${CMAKE_COMMAND}" "-DVIEWER=$<TARGET_FILE:flight_viewer_check>"
                    "-DBINARY_DIR=${CMAKE_CURRENT_BINARY_DIR}" "-DSOURCE_DIR=${CMAKE_SOURCE_DIR}"
                    -P "${CMAKE_SOURCE_DIR}/tests/enhanced_textures.cmake")
            set_tests_properties(flight_vulkan_enhanced_textures PROPERTIES
                ENVIRONMENT "SDL_VIDEO_DRIVER=offscreen;SDL_AUDIO_DRIVER=dummy"
                SKIP_REGULAR_EXPRESSION "AI runtime not configured" TIMEOUT 1000)
            add_test(NAME frontend_vulkan COMMAND frontend_test --vulkan "${CMAKE_CURRENT_BINARY_DIR}/menu-vulkan.bmp")
            add_test(NAME flight_vulkan_menu COMMAND flight_viewer_check --check-menu --test-mode)
            add_test(NAME flight_vulkan_portal_occlusion COMMAND flight_viewer_check --check-portals --no-sound)
            add_test(NAME flight_vulkan_model_occlusion COMMAND flight_viewer_check --check-models --no-sound)
            set_tests_properties(flight_vulkan_portal_occlusion flight_vulkan_model_occlusion PROPERTIES
                WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" ENVIRONMENT "SDL_VIDEO_DRIVER=offscreen")
            set_tests_properties(frontend_vulkan flight_vulkan_menu PROPERTIES
                WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" ENVIRONMENT "SDL_VIDEO_DRIVER=offscreen;SDL_AUDIO_DRIVER=dummy")
            add_test(NAME cinematic_vulkan_models COMMAND cinematic_test --vulkan)
            set_tests_properties(cinematic_vulkan_models PROPERTIES
                WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" ENVIRONMENT "SDL_VIDEO_DRIVER=offscreen")
            add_test(NAME flight_vulkan_cinematics COMMAND flight_viewer_check --check-cinematics --test-mode --no-sound)
            set_tests_properties(flight_vulkan_cinematics PROPERTIES
                WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" ENVIRONMENT "SDL_VIDEO_DRIVER=offscreen;SDL_AUDIO_DRIVER=dummy")
            add_test(NAME tunnel_vulkan_occlusion COMMAND tunnel_flight_test --vulkan-occlusion)
            set_tests_properties(tunnel_vulkan_occlusion PROPERTIES
                WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" ENVIRONMENT "SDL_VIDEO_DRIVER=offscreen")
            add_test(NAME flight_vulkan_fullhd_render COMMAND flight_viewer_check --check-widescreen --test-mode
                --output "${CMAKE_CURRENT_BINARY_DIR}/fullhd-vulkan.bmp")
            add_test(NAME flight_vulkan_render COMMAND flight_viewer_check --check-defaults --test-mode)
            add_test(NAME flight_vulkan_tunnel_pickups COMMAND flight_viewer_check --check-pickups --test-mode)
            add_test(NAME flight_vulkan_afterburner COMMAND flight_viewer_check --check-afterburner --test-mode)
            set_tests_properties(flight_vulkan_render flight_vulkan_tunnel_pickups flight_vulkan_afterburner flight_vulkan_fullhd_render PROPERTIES
                WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
                ENVIRONMENT "SDL_VIDEO_DRIVER=offscreen;SDL_AUDIO_DRIVER=dummy")
        endif()
        add_test(NAME flight_cinematics COMMAND flight_viewer_check --check-cinematics --test-mode --no-sound)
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

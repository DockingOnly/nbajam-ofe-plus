# nbajam - ReXGlue Recompiled Project
#
# SDK boilerplate lives in generated/rexglue.cmake.

cmake_minimum_required(VERSION 3.25)
project(nbajam LANGUAGES CXX)

set(REXGLUE_HOST_CODEGEN "" CACHE FILEPATH "Path to host rexglue executable for cross-compilation")
set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)  # compile_commands.json for clangd

# Release at -O2, as in 3on3NHL-recomp (its scoreboard broke at -O3). NBAJAM_O3 builds at -O3
# instead, for comparing the two (configure it in its own build folder).
option(NBAJAM_O3 "Build Release at -O3 instead of -O2" OFF)
if(NOT NBAJAM_O3)
    string(REPLACE "-O3" "-O2" CMAKE_CXX_FLAGS_RELEASE "${CMAKE_CXX_FLAGS_RELEASE}")
endif()

include(generated/rexglue.cmake)

# Sources
set(NBAJAM_SOURCES
    src/main.cpp
    src/kernel_stubs.cpp
    src/nbajam_achievements.cpp
    src/nbajam_boot.cpp
    src/nbajam_discord.cpp
    src/nbajam_prompts.cpp
    src/nbajam_remap.cpp
    src/nbajam_frame_clock.cpp
    src/nbajam_frame_rate.cpp
    src/nbajam_guest_log.cpp
    src/nbajam_highlights.cpp
    src/nbajam_out_of_memory.cpp
    src/nbajam_camera.cpp
    src/nbajam_inbound.cpp
    src/nbajam_input_script.cpp
    src/nbajam_jerseys.cpp
    src/nbajam_lockstep.cpp
    src/nbajam_mods.cpp
    src/nbajam_net.cpp
    src/nbajam_patch_notes.cpp
    src/nbajam_player_name.cpp
    src/nbajam_recomp_achievements.cpp
    src/nbajam_screens.cpp
    src/nbajam_settings.cpp
    src/nbajam_settings_menu.cpp
    src/nbajam_textures.cpp
)

if(WIN32)
    add_executable(nbajam WIN32 ${NBAJAM_SOURCES})
else()
    add_executable(nbajam ${NBAJAM_SOURCES})
endif()

rexglue_setup_target(nbajam GPU_PLUGINS xenos)

# The source id (src/source_id.cmake): a hash of what the game is built from, for online play's
# compat id. Regenerated when any of these files changes; only nbajam_net.cpp includes it.
file(GLOB_RECURSE NBAJAM_ID_FILES RELATIVE "${CMAKE_SOURCE_DIR}" CONFIGURE_DEPENDS
     "${CMAKE_SOURCE_DIR}/src/*" "${CMAKE_SOURCE_DIR}/thirdparty/*")
# Of Dock UI, only what the game compiles: its launcher library and tools are built in place
# (bin\, obj\), which would change the id from one PC to the next.
list(FILTER NBAJAM_ID_FILES EXCLUDE REGEX "^thirdparty/dock-ui/")
file(GLOB_RECURSE NBAJAM_DOCK_ID_FILES RELATIVE "${CMAKE_SOURCE_DIR}" CONFIGURE_DEPENDS
     "${CMAKE_SOURCE_DIR}/thirdparty/dock-ui/include/*" "${CMAKE_SOURCE_DIR}/thirdparty/dock-ui/src/*")
list(APPEND NBAJAM_ID_FILES ${NBAJAM_DOCK_ID_FILES} thirdparty/dock-ui/CMakeLists.txt)
list(APPEND NBAJAM_ID_FILES CMakeLists.txt nbajam.toml nbajam_functions.toml nbajam_manifest.toml
     generated/rexglue.cmake)
list(TRANSFORM NBAJAM_ID_FILES PREPEND "${CMAKE_SOURCE_DIR}/" OUTPUT_VARIABLE NBAJAM_ID_DEPENDS)
set(NBAJAM_SOURCE_ID_H "${CMAKE_BINARY_DIR}/generated_id/nbajam_source_id.h")
string(REPLACE ";" "\n" NBAJAM_ID_LIST "${NBAJAM_ID_FILES}")
file(CONFIGURE OUTPUT "${CMAKE_BINARY_DIR}/generated_id/files.txt" CONTENT "${NBAJAM_ID_LIST}\n")
add_custom_command(
    OUTPUT "${NBAJAM_SOURCE_ID_H}"
    COMMAND "${CMAKE_COMMAND}" "-DROOT=${CMAKE_SOURCE_DIR}" "-DOUT=${NBAJAM_SOURCE_ID_H}"
            "-DLIST=${CMAKE_BINARY_DIR}/generated_id/files.txt"
            -P "${CMAKE_SOURCE_DIR}/src/source_id.cmake"
    DEPENDS ${NBAJAM_ID_DEPENDS}
    COMMENT "Hashing the sources for online play's compat id"
    VERBATIM)
target_sources(nbajam PRIVATE "${NBAJAM_SOURCE_ID_H}")
target_include_directories(nbajam PRIVATE "${CMAKE_BINARY_DIR}/generated_id")
# Online play is built in: nbajam_net.cpp answers the user-name calls itself, so
# nbajam_player_name.cpp leaves them to it.
target_compile_definitions(nbajam PRIVATE NBAJAM_ONLINE=1)

# Dock UI (thirdparty/dock-ui, a git submodule): the shared look of our recomps' overlays, the
# unlock toasts and the achievements panel (NbajamApp derives from dock::App). Its fonts
# (Inter, in dock-fonts next to the exe) are only used outside Windows.
if(NOT EXISTS "${CMAKE_SOURCE_DIR}/thirdparty/dock-ui/CMakeLists.txt")
    message(FATAL_ERROR "thirdparty/dock-ui is empty: run 'git submodule update --init'.")
endif()
add_subdirectory(thirdparty/dock-ui)
target_link_libraries(nbajam PRIVATE dock_ui_rex)
dock_ui_copy_fonts(nbajam)

# Recomp Achievements (thirdparty/rl-achievements, see THIRD_PARTY.md): passes the game's
# unlocks on to RecompLauncher (src/nbajam_recomp_achievements.cpp). Does nothing outside it.
enable_language(C)
add_subdirectory(thirdparty/rl-achievements EXCLUDE_FROM_ALL)
# Its C runtime calls (getenv, strncpy, sprintf) are fine as used; keep the build log quiet.
target_compile_definitions(rl_achievements PRIVATE _CRT_SECURE_NO_WARNINGS)
target_link_libraries(nbajam PRIVATE rl_achievements)
if(WIN32)
    target_link_libraries(nbajam PRIVATE dxgi)  # the frame clock watches the display's refresh
    target_link_libraries(nbajam PRIVATE ws2_32)  # online play's sockets (nbajam_net.cpp)
endif()

# Default settings, read by the runtime from the executable's folder, and the patch notes the
# JAMnet panel shows.
add_custom_command(TARGET nbajam POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        ${CMAKE_CURRENT_SOURCE_DIR}/nbajam.toml
        $<TARGET_FILE_DIR:nbajam>/nbajam.toml
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        ${CMAKE_CURRENT_SOURCE_DIR}/patch_notes.txt
        $<TARGET_FILE_DIR:nbajam>/patch_notes.txt
    VERBATIM
)

# The SDK copies its DLLs next to the exe only when nbajam.exe relinks, which an SDK-only
# change (GPU code especially: rexgpu-xenos.dll is loaded at run time, never linked) doesn't
# cause. Copy them on every build instead; copy_if_different skips unchanged ones.
if(WIN32)
    add_custom_target(nbajam_sdk_dlls ALL
        COMMAND "$<$<BOOL:$<TARGET_RUNTIME_DLLS:nbajam>>:${CMAKE_COMMAND};-E;copy_if_different;$<TARGET_RUNTIME_DLLS:nbajam>;$<TARGET_FILE_DIR:nbajam>>"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            $<TARGET_FILE:rex::gpu-xenos>
            $<TARGET_FILE_DIR:nbajam>
        COMMAND_EXPAND_LISTS
        VERBATIM
    )
    # After the link, so its own copy and this one don't race.
    add_dependencies(nbajam_sdk_dlls nbajam)
endif()

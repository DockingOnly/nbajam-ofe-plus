# nbajam - ReXGlue Recompiled Project
#
# SDK boilerplate lives in generated/rexglue.cmake.

cmake_minimum_required(VERSION 3.25)
project(nbajam LANGUAGES CXX)

set(REXGLUE_HOST_CODEGEN "" CACHE FILEPATH "Path to host rexglue executable for cross-compilation")
set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)  # compile_commands.json for clangd

# Release at -O2, as in 3on3NHL-recomp (its scoreboard broke at -O3). Revisit once the game runs.
string(REPLACE "-O3" "-O2" CMAKE_CXX_FLAGS_RELEASE "${CMAKE_CXX_FLAGS_RELEASE}")

include(generated/rexglue.cmake)

# Sources
set(NBAJAM_SOURCES
    src/main.cpp
    src/kernel_stubs.cpp
    src/nbajam_guest_log.cpp
    src/nbajam_input_script.cpp
    src/nbajam_mods.cpp
    src/nbajam_screens.cpp
)

if(WIN32)
    add_executable(nbajam WIN32 ${NBAJAM_SOURCES})
else()
    add_executable(nbajam ${NBAJAM_SOURCES})
endif()

rexglue_setup_target(nbajam GPU_PLUGINS xenos)

# Default settings, read by the runtime from the executable's folder.
add_custom_command(TARGET nbajam POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        ${CMAKE_CURRENT_SOURCE_DIR}/nbajam.toml
        $<TARGET_FILE_DIR:nbajam>/nbajam.toml
    VERBATIM
)

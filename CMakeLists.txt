# Red Baron (Dynamix, DOS, 1990), statically recompiled.
#
# Run `py tools/unpack.py <your CD>` and `py tools/lift.py` first; the lifted C
# goes to work/<program>/gen and is never committed. Needs pcrecomp main (#292
# or later).
#
#   cmake -B build -A Win32 -DPCRECOMP_HOME=../pcrecomp
#   cmake --build build --config Release --target redbaron
cmake_minimum_required(VERSION 3.20)
project(redbaron C CXX)

set(CMAKE_C_STANDARD 11)
set(CMAKE_CXX_STANDARD 17)
option(RB_TRACE "record lifted calls (slow)" OFF)

set(PCRECOMP_HOME "$ENV{PCRECOMP_HOME}" CACHE PATH "pcrecomp checkout")
if(NOT PCRECOMP_HOME)
    get_filename_component(PCRECOMP_HOME "${CMAKE_SOURCE_DIR}/../pcrecomp" ABSOLUTE)
endif()
if(NOT EXISTS "${PCRECOMP_HOME}/runtime/recomp16/codeblob.h")
    message(FATAL_ERROR "pcrecomp not found: set PCRECOMP_HOME to a checkout of https://github.com/sp00nznet/pcrecomp")
endif()
include("${PCRECOMP_HOME}/cmake/pcrecomp_present.cmake")

if(MSVC)
    add_compile_options(/W1 /wd4996 /wd4244 /wd4146 /wd4102 /wd4101 /wd4267 /wd4018 /wd4305 /bigobj)
    add_compile_definitions(_CRT_SECURE_NO_WARNINGS)
    add_link_options(/STACK:67108864)   # lifted call chains are deep
else()
    add_compile_options(-w -fwrapv -fno-strict-aliasing)   # 16-bit arithmetic wraps, and the lifted C aliases freely
endif()

add_library(ymfm STATIC
    third_party/ymfm/ymfm_opl.cpp third_party/ymfm/ymfm_adpcm.cpp third_party/ymfm/ymfm_pcm.cpp)
target_include_directories(ymfm PUBLIC third_party/ymfm)

# One executable, three lifted programs.
if(EXISTS "${CMAKE_SOURCE_DIR}/work/mb/gen/files.cmake")
    foreach(id ps rb mb)
        include(work/${id}/gen/files.cmake)
    endforeach()
    add_executable(redbaron src/main.c src/machine.c src/dos.c src/vga.c src/audio.c src/x87.c src/host.c src/pilot.c src/hd3d.c src/opl.cpp
                   ${lifted})
    target_include_directories(redbaron PRIVATE src "${PCRECOMP_HOME}/runtime")
    target_link_libraries(redbaron PRIVATE ymfm winmm)
    pcrecomp_present(redbaron)
    if(RB_TRACE)
        target_compile_definitions(redbaron PRIVATE RECOMP_TRACE RB_DEBUG)
        target_compile_options(redbaron PRIVATE /Zi /Oy- $<$<C_COMPILER_ID:Clang>:/clang:-fno-omit-frame-pointer>)
        target_link_options(redbaron PRIVATE /DEBUG /PDBALTPATH:%_PDB%)
    endif()
else()
    message(STATUS "no lifted code in work/ -- run tools/lift.py")
endif()

# The hardware models on their own, no game data needed: what CI runs.
add_executable(selftest tests/selftest.c src/vga.c src/x87.c src/audio.c src/opl.cpp)
target_include_directories(selftest PRIVATE src "${PCRECOMP_HOME}/runtime")
target_link_libraries(selftest PRIVATE ymfm)

cmake_minimum_required(VERSION 3.16)

set(VR_CXX_COMPILER /opt/gcc-16/bin/g++)
if (NOT DEFINED CMAKE_CXX_COMPILER)
    if (NOT EXISTS ${VR_CXX_COMPILER})
        message(FATAL_ERROR "GCC 16 not found at ${VR_CXX_COMPILER}; the registries need -freflection.")
    endif()
    set(CMAKE_CXX_COMPILER ${VR_CXX_COMPILER})
elseif (NOT CMAKE_CXX_COMPILER MATCHES "gcc-16")
    message(FATAL_ERROR
        "This tree needs GCC 16 (build/ is configured for ${CMAKE_CXX_COMPILER}). "
        "Delete build/CMakeCache.txt and build/CMakeFiles, then configure again.")
endif()

project(VirtualRouter LANGUAGES CXX)

set(CMAKE_CXX_STANDARD_REQUIRED True)
set(CMAKE_CXX_STANDARD_LIBRARIES "${CMAKE_CXX_STANDARD_LIBRARIES} -latomic")
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_SOURCE_DIR}/build)
set(CMAKE_BUILD_PARALLEL_LEVEL 8)

add_compile_options(-std=c++26 -freflection -Wall -Wno-unused-parameter -fno-strict-aliasing)
add_link_options(-fuse-ld=mold -Wl,--thread-count=8)

option(BUILD_STATIC_ROUTER "Build only a full static VirtualRouterExec" OFF)
option(ENABLE_DEBUG_SYMBOLS "Include -g and -rdynamic for crash backtrace" ON)
option(ENABLE_BUILD_PROFILE "Enabled GCC template time-trace and time-report" OFF)

# SCRIPTS

include(cmake/ConfigIncludes.cmake)
include(cmake/ActionIncludes.cmake)

generate_config_includes(
    "${CMAKE_SOURCE_DIR}/VirtualRouter/src/registry/config"
    "${CMAKE_SOURCE_DIR}/VirtualRouter/src/registry/config/ConfigIncludes.hpp"
)
generate_action_includes(
    "${CMAKE_SOURCE_DIR}/VirtualRouter/src/registry/action"
    "${CMAKE_SOURCE_DIR}/VirtualRouter/src/registry/action/ActionIncludes.hpp"
)

add_custom_target(copy_resources ALL
    COMMAND ${CMAKE_COMMAND} -E copy_directory
            ${CMAKE_SOURCE_DIR}/VirtualRouter/configs
            ${CMAKE_BINARY_DIR}/configs
    COMMAND ${CMAKE_COMMAND} -E copy_directory
            ${CMAKE_SOURCE_DIR}/VirtualRouter/commands
            ${CMAKE_BINARY_DIR}/commands
    COMMAND ${CMAKE_COMMAND} -E copy_directory
            ${CMAKE_SOURCE_DIR}/VirtualRouter/dir
            ${CMAKE_BINARY_DIR}/dir
    COMMENT "Copying configs/, commands/ and dir/ to build folder"
)

# CCACHE
find_program(CCACHE_PROGRAM ccache)
if (CCACHE_PROGRAM)
    set(CMAKE_C_COMPILER_LAUNCHER   ${CCACHE_PROGRAM})
    set(CMAKE_CXX_COMPILER_LAUNCHER ${CCACHE_PROGRAM})
endif()

# BUILD
if (BUILD_STATIC_ROUTER)
    message(STATUS "Building in FULLY STATIC mode")

    # Force static libraries only
    set(CMAKE_FIND_LIBRARY_SUFFIXES ".a")
    set(BUILD_SHARED_LIBS OFF)

    if (ENABLE_DEBUG_SYMBOLS)
        message(STATUS "Including debug symbols (-g -gsplit-dwarf -rdynamic)")
        add_compile_options(-g -gsplit-dwarf)
    else()
        message(STATUS "Debug symbols disabled (release / stripped build)")
        # No -ffat-lto-objects: CMAKE_INTERPROCEDURAL_OPTIMIZATION already passes -flto=auto
        # -fno-fat-lto-objects, and overriding that makes every TU emit real code at compile
        # time and then emit it again through LTO at link time (~23% slower compiles, 30% bigger objects).
        # -ffunction-sections/-fdata-sections buy nothing here either: under LTO the linker plugin
        # discards unused IR itself instead of relying on --gc-sections.
        add_compile_options(-O2)
        add_link_options(-s)
        set(CMAKE_INTERPROCEDURAL_OPTIMIZATION TRUE)
    endif()

    add_subdirectory(VirtualRouter)

else()
    set(CMAKE_INTERPROCEDURAL_OPTIMIZATION FALSE)

    # keep your debug-ish flags as-is
    add_compile_options(
        -O0
        -g1
        #-ffunction-sections
        #-fdata-sections
        -fno-inline-functions
        -fno-inline-small-functions
        #-fsanitize=address
        #-gz
        -gdwarf-4
        #-gsplit-dwarf
        -fno-omit-frame-pointer
        #-fno-ident
        -ftemplate-backtrace-limit=0
        -fno-strict-aliasing
        -Wall -Wextra -Wpedantic -Wshadow -Wcast-align -Wconversion -Wsign-conversion
    )

    # Vector Profiling
    if (ENABLE_BUILD_PROFILE AND CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
        add_compile_options(-ftime-report)
    endif()

    add_compile_definitions(DEBUG)
    add_link_options(-Wl,--compress-debug-sections=zlib)

    # External Dependencies (visible to subdirs)
    find_package(ZLIB REQUIRED)

    message(STATUS "Building in NORMAL (dynamic + test + utils) mode")
    enable_testing()
    add_subdirectory(VirtualRouter)
    #add_subdirectory(Utils)
    add_subdirectory(Tests)
endif()


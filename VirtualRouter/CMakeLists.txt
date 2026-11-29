set(TELNET_LIBRARIES /usr/lib/x86_64-linux-gnu/libtelnet.so)
set(TELNET_INCLUDE_DIR /usr/include)

if (NOT EXISTS ${TELNET_LIBRARIES} OR NOT EXISTS ${TELNET_INCLUDE_DIR}/libtelnet.h)
    message(FATAL_ERROR "libtelnet not found in expected paths. Please verify installation.")
endif()

# ----- Paths inside VirtualRouter/ -----
set(VR_ROOT     ${CMAKE_CURRENT_SOURCE_DIR})
set(VR_SRC      ${VR_ROOT}/src)
set(VR_COMMON   ${VR_ROOT}/common)
set(VR_TYPES    ${VR_ROOT}/types)

# Base roots (always exposed)
set(VR_PUBLIC_INCLUDE_ROOTS
    ${VR_SRC}
    ${VR_COMMON}
    ${VR_TYPES}
    ${TELNET_INCLUDE_DIR}
)

# Optional additional public src paths
set(VR_PUBLIC_INCLUDE_DIRS
    core
    utils
    routing
    services
    transport
    types
)

# Expand rel paths under src/
foreach(rel ${VR_PUBLIC_INCLUDE_DIRS})
    list(APPEND VR_PUBLIC_INCLUDE_ROOTS "${VR_SRC}/${rel}")
endforeach()


# ----- Sources: dynamic, cpp-only -----
file(GLOB_RECURSE VR_SRC_CPP      CONFIGURE_DEPENDS ${VR_SRC}/*.cpp)
file(GLOB_RECURSE VR_COMMON_CPP   CONFIGURE_DEPENDS ${VR_COMMON}/*.cpp)
file(GLOB_RECURSE VR_TYPES_CPP    CONFIGURE_DEPENDS ${VR_TYPES}/*.cpp)

# Remove main.cpp from library so it compiles alone
list(FILTER VR_SRC_CPP EXCLUDE REGEX "/main\\.cpp$")

option(VR_ENABLE_WEB "Build the web/ API (needs a JSON serializer)" OFF)
if (NOT VR_ENABLE_WEB)
    list(FILTER VR_SRC_CPP EXCLUDE REGEX "/web/")
endif()

# core/Global.cpp deletes the two DHCP servers through Global.h's forward declarations, which GCC 16
# reports as an error. The destructor cannot be given both class definitions: dhcpv4/DhcpServer.h and
# dhcpv6/Dhcpv6Server.h each define services::dhcp::Configs, DhcpNetworkConfig and DhcpNetwork, so they
# cannot share a translation unit. Neither member is ever assigned yet, so this is a build-level stand-in
# until those structs are renamed apart and Global.cpp can include both headers.
set_source_files_properties(src/core/Global.cpp PROPERTIES COMPILE_OPTIONS "-Wno-delete-incomplete")

# The show engine is where a `show` of thousands of rows spends its time: in a debug build (-O0, no inlining) every
# std::string/std::vector/std::span call in it is real, which makes such a show 10-25x slower. These files — the show
# engine, the format and image readers, and the executor and renderer that instantiate ShowContext.hpp's prop-fetching
# templates — are compiled optimized whatever the build type (-g stays). Turn it off to step through them.
option(VR_OPTIMIZE_SHOW_IN_DEBUG "Compile the show engine optimized even in a debug build" ON)
if (VR_OPTIMIZE_SHOW_IN_DEBUG)
    file(GLOB_RECURSE VR_SHOW_ENGINE_CPP CONFIGURE_DEPENDS ${VR_SRC}/registry/show/*.cpp)
    list(APPEND VR_SHOW_ENGINE_CPP
        ${VR_SRC}/command/show/Formats.cpp
        ${VR_SRC}/command/Image.cpp
        ${VR_SRC}/cli/execution/ShowExecutor.cpp)
    set_source_files_properties(${VR_SHOW_ENGINE_CPP} PROPERTIES
        COMPILE_OPTIONS "-O2;-finline-functions;-finline-small-functions")
endif()

add_library(VirtualRouter STATIC
    ${VR_SRC_CPP}
    ${VR_COMMON_CPP}
    ${VR_TYPES_CPP}
)

# ----- INCLUDE POLICY (this is the entire point) -----
target_include_directories(VirtualRouter PUBLIC ${VR_PUBLIC_INCLUDE_ROOTS})

target_link_libraries(VirtualRouter PRIVATE
    ${TELNET_LIBRARIES}
    pthread
)

# ----- Executable: isolated compile unit -----
add_executable(VirtualRouterExec ${VR_SRC}/main.cpp)
target_link_libraries(VirtualRouterExec PRIVATE VirtualRouter)

if (VR_ENABLE_WEB)
    target_compile_definitions(VirtualRouter    PUBLIC  VR_ENABLE_WEB)
    target_compile_definitions(VirtualRouterExec PRIVATE VR_ENABLE_WEB)
endif()


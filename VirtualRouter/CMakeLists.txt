cmake_minimum_required(VERSION 2.10)

project(VirtualRouter)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED True)

include_directories(
    ${PROJECT_SOURCE_DIR}/Background
    ${PROJECT_SOURCE_DIR}/Dir
    ${PROJECT_SOURCE_DIR}/Libraries
    ${PROJECT_SOURCE_DIR}/Commands
)

set(SOURCES
    main.cpp
    Configs.cpp
    Console.cpp
    Functions.cpp
    Interface.cpp
    Terminal.cpp
    CommandProcessing.cpp
    Background/Decapsulation.cpp
    Background/Encapsulation.cpp
    Background/Que.cpp
    Background/RoutingTable.cpp
    Background/Time.cpp
    Background/Ingress.cpp
    Background/Egress.cpp
    Background/Process.cpp
    Libraries/pugixml.cpp
)

set(CMAKE_CXX_FLAGS_DEBUG "${CMAKE_CXX_FLAGS_DEBUG} -g -O0 -Wall -Wextra -Wpedantic -Wshadow -Wnon-virtual-dtor -Wold-style-cast -Wcast-align -Wunused -Woverloaded-virtual -Wconversion -Wsign-conversion -Wmisleading-indentation -Wduplicated-cond -Wduplicated-branches -Wlogical-op -Wnull-dereference -Wuseless-cast -Wdouble-promotion -Wformat=2")


# Find and link libpcap
find_package(PkgConfig REQUIRED)
pkg_check_modules(PCAP REQUIRED libpcap)
include_directories(${PCAP_INCLUDE_DIRS})
link_directories(${PCAP_LIBRARY_DIRS})

add_executable(VirtualRouter ${SOURCES})

target_link_libraries(VirtualRouter pthread ${PCAP_LIBRARIES})

cmake_minimum_required(VERSION 2.10)

project(VirtualRouter)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED True)

include_directories(
    ${PROJECT_SOURCE_DIR}/Background/Packet/include
    ${PROJECT_SOURCE_DIR}/Background/Protocols/include
    ${PROJECT_SOURCE_DIR}/Background/Services/include
    ${PROJECT_SOURCE_DIR}/Dir
    ${PROJECT_SOURCE_DIR}/Common
    ${PROJECT_SOURCE_DIR}/Configs
    ${PROJECT_SOURCE_DIR}/include
)

set(SOURCES
    main.cpp
    src/Configs.cpp
    src/Console.cpp
    src/Functions.cpp
    src/Interface.cpp
    src/Terminal.cpp
    src/CommandProcessing.cpp
    Background/Packet/src/Decapsulation.cpp
    Background/Packet/src/Encapsulation.cpp
    Background/Packet/src/RoutingTable.cpp
    Background/Packet/src/Ingress.cpp
    Background/Packet/src/Egress.cpp
    Background/Packet/src/Process.cpp
    Background/Services/src/Time.cpp
    Common/pugixml.cpp
)

set(CMAKE_CXX_FLAGS_DEBUG "${CMAKE_CXX_FLAGS_DEBUG} -g -O0 -Wall -Wextra -Wpedantic -Wshadow -Wnon-virtual-dtor -Wold-style-cast -Wcast-align -Wunused -Woverloaded-virtual -Wconversion -Wsign-conversion -Wmisleading-indentation -Wduplicated-cond -Wduplicated-branches -Wlogical-op -Wnull-dereference -Wuseless-cast -Wdouble-promotion -Wformat=2")


# Find and link libpcap
find_package(PkgConfig REQUIRED)
pkg_check_modules(PCAP REQUIRED libpcap)
include_directories(${PCAP_INCLUDE_DIRS})
link_directories(${PCAP_LIBRARY_DIRS})

add_executable(VirtualRouter ${SOURCES})

target_link_libraries(VirtualRouter pthread ${PCAP_LIBRARIES})

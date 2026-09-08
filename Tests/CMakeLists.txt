enable_testing()

# Make sure these are before you call add_subdirectory
find_package(GTest REQUIRED)

# Directories under Tests/ to exclude from suite discovery
set(IGNORE_DIRS
    Routing2
)

# Add all test files recursively
file(GLOB SUB_DIRS LIST_DIRECTORIES true "${CMAKE_CURRENT_SOURCE_DIR}/*")

set(GTEST_SOURCES)
set(ALL_INCLUDES)
set(ALL_SOURCES)

foreach(DIR ${SUB_DIRS})
    get_filename_component(DIR_BASENAME "${DIR}" NAME)

    if(DIR_BASENAME IN_LIST IGNORE_DIRS)
        continue()
    endif()

    if(IS_DIRECTORY "${DIR}/src")
        file(GLOB GTESTS
            "${DIR}/src/*.cpp"
        )
        file(GLOB_RECURSE SOURCES CONFIGURE_DEPENDS
            "${DIR}/src/*.cpp"
            "${DIR}/src/*.hpp"
            "${DIR}/src/*.h"
        )
        list(APPEND GTEST_SOURCES ${GTESTS})
        list(APPEND ALL_INCLUDES "${DIR}/src")
        list(APPEND ALL_SOURCES ${SOURCES})
    endif()
endforeach()

# Add all runner files recursively
file(GLOB_RECURSE TEST_SOURCES CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/src/*.h*"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/*.hpp*"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp*"
)

# Generate suite directory map
set(MAP_ENTRIES "")

foreach(FILE_PATH ${GTEST_SOURCES})
    get_filename_component(DIR_PATH ${FILE_PATH} DIRECTORY)
    file(RELATIVE_PATH DIR_NAME "${CMAKE_CURRENT_SOURCE_DIR}" "${DIR_PATH}")

    get_filename_component(DIR_NAME "${DIR_NAME}" DIRECTORY)

    file(READ ${FILE_PATH} FILE_CONTENTS)

    string(REGEX MATCHALL "TEST(_F)?\\(([^,]+)" FOUND_TESTS "${FILE_CONTENTS}")

    set(FILE_SUITE_NAMES "")

    foreach(TEST_MATCH ${FOUND_TESTS})
        string(REGEX REPLACE "TEST(_F)?\\(" "" SUITE_NAME "${TEST_MATCH}")
        string(STRIP "${SUITE_NAME}" SUITE_NAME)

        list(APPEND FILE_SUITE_NAMES "${SUITE_NAME}")
    endforeach()

    string(REGEX MATCHALL "class[ \t]+([A-Za-z_][A-Za-z0-9_]*)[ \t]*:[ \t]*(public[ \t]+)?::testing::Test" FOUND_SUITES "${FILE_CONTENTS}")

    foreach(SUITE_MATCH ${FOUND_SUITES})
        string(REGEX REPLACE "class[ \t]+([A-Za-z_][A-Za-z0-9_]*).*" "\\1" SUITE_NAME "${SUITE_MATCH}")

        list(APPEND FILE_SUITE_NAMES "${SUITE_NAME}")
    endforeach()

    list(REMOVE_DUPLICATES FILE_SUITE_NAMES)

    foreach(SUITE_NAME ${FILE_SUITE_NAMES})
        set(MAP_ENTRIES "${MAP_ENTRIES}        {\"${SUITE_NAME}\", \"${DIR_NAME}\"},\n")
    endforeach()
endforeach()

set(HEADER_CODE "
// GeneratedSuiteMap.h

#ifndef GENERATED_SUITE_MAP_H
#define GENERATED_SUITE_MAP_H

#include <map>
#include <string>

inline const std::map<std::string, std::string>& getSuiteGeneratedMap() {
    static const std::map<std::string, std::string> suiteToDir = {${MAP_ENTRIES}};
    return suiteToDir;
}

#endif // GENERATED_SUITE_MAP_H
")

file(WRITE "${CMAKE_CURRENT_SOURCE_DIR}/src/gtest/GeneratedSuiteMap.h" "${HEADER_CODE}")

# All test files in one
add_executable(TestSelection
    ${TEST_SOURCES}
    ${ALL_SOURCES}
)

target_compile_definitions(TestSelection PRIVATE
    ROUTING_ROOT="${CMAKE_CURRENT_SOURCE_DIR}/Routing/src"
    ROUTING_BACKEND_DIR="${CMAKE_CURRENT_SOURCE_DIR}/Routing"
)

# Include all test source paths
target_include_directories(TestSelection PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
    ${ALL_INCLUDES}
    $<TARGET_PROPERTY:VirtualRouter,INTERFACE_INCLUDE_DIRECTORIES>
)

# Link everything
target_link_libraries(TestSelection PRIVATE
    VirtualRouter
    GTest::GTest
    GTest::Main
    GTest::gmock
    GTest::gmock_main
    pthread
)

# Register it for ctest
add_test(NAME TestSelection COMMAND TestSelection)

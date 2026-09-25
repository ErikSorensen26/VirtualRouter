function(generate_action_includes SOURCE_DIR OUTPUT_FILE)
    file(GLOB SUBDIRECTORIES
        LIST_DIRECTORIES true
        "${SOURCE_DIR}/*"
    )

    get_filename_component(OUTPUT_DIR "${OUTPUT_FILE}" DIRECTORY)
    file(MAKE_DIRECTORY "${OUTPUT_DIR}")

    file(WRITE "${OUTPUT_FILE}"
        "// This file is generated. Do not edit manually.\n\n"
        "#ifndef ACTION_INCLUDES_HPP\n"
        "#define ACTION_INCLUDES_HPP\n\n"
    )

    foreach(DIR ${SUBDIRECTORIES})
        if (IS_DIRECTORY "${DIR}")
            file(GLOB HEADERS "${DIR}/*.h")

            foreach(HEADER ${HEADERS})
                file(RELATIVE_PATH RELATIVE_HEADER
                    "${SOURCE_DIR}"
                    "${HEADER}"
                )

                file(APPEND "${OUTPUT_FILE}"
                    "#include \"${RELATIVE_HEADER}\" \/\/ IWYU pragma: keep\n"
                )
            endforeach()
        endif()
    endforeach()

    file(APPEND "${OUTPUT_FILE}"
        "\n#endif // ACTION_REGISTRY_INCLUDES_HPP\n"
    )
endfunction()


# The MIT License
#
# Copyright (C) 2026 Alexander Saprykin <saprykin.spb@gmail.com>
#
# Permission is hereby granted, free of charge, to any person obtaining
# a copy of this software and associated documentation files (the
# 'Software'), to deal in the Software without restriction, including
# without limitation the rights to use, copy, modify, merge, publish,
# distribute, sublicense, and/or sell copies of the Software, and to
# permit persons to whom the Software is furnished to do so, subject to
# the following conditions:
#
# The above copyright notice and this permission notice shall be
# included in all copies or substantial portions of the Software.
#
# THE SOFTWARE IS PROVIDED 'AS IS', WITHOUT WARRANTY OF ANY KIND,
# EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF
# MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT.
# IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY
# CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT,
# TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE
# SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.

function (plibsys_add_format_targets)
        find_program (PLIBSYS_CLANG_FORMAT_EXECUTABLE
                NAMES clang-format
                NO_CMAKE_FIND_ROOT_PATH
        )
        mark_as_advanced (PLIBSYS_CLANG_FORMAT_EXECUTABLE)

        if (NOT PLIBSYS_CLANG_FORMAT_EXECUTABLE)
                message (STATUS "Formatting targets disabled: clang-format not found")
                return ()
        endif()

        # The .clang-format style relies on options introduced in clang-format 22
        # (IndentPPDirectives: Leave, AlignFunctionDeclarations, ...). Older
        # versions reject the style or reformat files differently, so skip the
        # formatting targets when the found clang-format is too old.
        execute_process (
                COMMAND "${PLIBSYS_CLANG_FORMAT_EXECUTABLE}" --version
                RESULT_VARIABLE PLIBSYS_CLANG_FORMAT_VERSION_RESULT
                OUTPUT_VARIABLE PLIBSYS_CLANG_FORMAT_VERSION
                ERROR_VARIABLE PLIBSYS_CLANG_FORMAT_VERSION_ERROR
                OUTPUT_STRIP_TRAILING_WHITESPACE
        )

        set (PLIBSYS_CLANG_FORMAT_VERSION_MAJOR "")
        set (PLIBSYS_CLANG_FORMAT_VERSION_NUMBER "")
        if (PLIBSYS_CLANG_FORMAT_VERSION_RESULT EQUAL 0)
                if (PLIBSYS_CLANG_FORMAT_VERSION MATCHES "clang-format version ([0-9]+)[.]([0-9]+)[.]([0-9]+)")
                        set (PLIBSYS_CLANG_FORMAT_VERSION_MAJOR "${CMAKE_MATCH_1}")
                        set (PLIBSYS_CLANG_FORMAT_VERSION_NUMBER "${CMAKE_MATCH_1}.${CMAKE_MATCH_2}.${CMAKE_MATCH_3}")
                elseif (PLIBSYS_CLANG_FORMAT_VERSION MATCHES "clang-format version ([0-9]+)[.]([0-9]+)")
                        set (PLIBSYS_CLANG_FORMAT_VERSION_MAJOR "${CMAKE_MATCH_1}")
                        set (PLIBSYS_CLANG_FORMAT_VERSION_NUMBER "${CMAKE_MATCH_1}.${CMAKE_MATCH_2}")
                endif()
        endif()

        if (PLIBSYS_CLANG_FORMAT_VERSION_MAJOR STREQUAL "" OR PLIBSYS_CLANG_FORMAT_VERSION_MAJOR LESS 22)
                set (PLIBSYS_CLANG_FORMAT_VERSION_DETAIL "${PLIBSYS_CLANG_FORMAT_VERSION_NUMBER}")
                if (PLIBSYS_CLANG_FORMAT_VERSION_DETAIL STREQUAL "")
                        set (PLIBSYS_CLANG_FORMAT_VERSION_DETAIL "unknown")
                endif()
                message (STATUS "Formatting targets disabled: clang-format 22+ is required, "
                        "found: ${PLIBSYS_CLANG_FORMAT_VERSION_DETAIL}")
                return ()
        endif()

        message (STATUS "Formatting targets enabled: clang-format ${PLIBSYS_CLANG_FORMAT_VERSION_NUMBER}")

        foreach (PLIBSYS_FORMAT_TARGET format format-check)
                set (PLIBSYS_FORMAT_CHECK OFF)
                if (PLIBSYS_FORMAT_TARGET STREQUAL "format-check")
                        set (PLIBSYS_FORMAT_CHECK ON)
                endif()

                add_custom_target (${PLIBSYS_FORMAT_TARGET}
                        COMMAND "${CMAKE_COMMAND}"
                                "-DPLIBSYS_FORMAT_SOURCE_DIR=${PROJECT_SOURCE_DIR}"
                                "-DPLIBSYS_FORMAT_EXECUTABLE=${PLIBSYS_CLANG_FORMAT_EXECUTABLE}"
                                "-DPLIBSYS_FORMAT_CHECK=${PLIBSYS_FORMAT_CHECK}"
                                -P "${PROJECT_SOURCE_DIR}/cmake/RunClangFormat.cmake"
                        COMMENT "Running ${PLIBSYS_FORMAT_TARGET} with clang-format"
                        VERBATIM
                )
        endforeach()
endfunction()

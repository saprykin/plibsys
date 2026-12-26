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


find_package (Doxygen)

if (DOXYGEN_FOUND)
        if (NOT DOXYGEN_VERSION)
                execute_process (
                        COMMAND ${DOXYGEN_EXECUTABLE} --version
                        OUTPUT_VARIABLE DOXYGEN_VERSION
                        OUTPUT_STRIP_TRAILING_WHITESPACE
                )
        endif()

        if (DOXYGEN_VERSION VERSION_LESS "1.9.1")
                message (STATUS "Doxygen 1.9.1 or newer is required, found ${DOXYGEN_VERSION}. "
                        "Documentation will not be built")
        else()
                set (DOXYGEN_AWESOME_DIR "${PROJECT_SOURCE_DIR}/3dparty/doxygen-awesome-css")

                if (NOT EXISTS "${DOXYGEN_AWESOME_DIR}/doxygen-awesome.css")
                        message (FATAL_ERROR "Doxygen Awesome theme not found at ${DOXYGEN_AWESOME_DIR}. "
                                "Initialize the git submodule with: git submodule update --init --recursive")
                endif()

                configure_file (${PROJECT_SOURCE_DIR}/Doxyfile.in ${PROJECT_BINARY_DIR}/Doxyfile)

                add_custom_target (doc ALL
                        COMMAND ${DOXYGEN_EXECUTABLE} Doxyfile
                        WORKING_DIRECTORY ${PROJECT_BINARY_DIR}
                        COMMENT "Generating API documentation with Doxygen"
                        VERBATIM
                )

                install (DIRECTORY ${PROJECT_BINARY_DIR}/doc/html DESTINATION share/doc)
        endif()
endif()

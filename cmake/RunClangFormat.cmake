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

# Discover files at invocation time, including files added since configuration.
set (PLIBSYS_FORMAT_FILES "")
foreach (PLIBSYS_FORMAT_EXTENSION c h cpp hpp)
        file (GLOB PLIBSYS_FORMAT_MATCHES
                "${PLIBSYS_FORMAT_SOURCE_DIR}/src/*.${PLIBSYS_FORMAT_EXTENSION}"
                "${PLIBSYS_FORMAT_SOURCE_DIR}/tests/*.${PLIBSYS_FORMAT_EXTENSION}"
                "${PLIBSYS_FORMAT_SOURCE_DIR}/platforms/*/*.${PLIBSYS_FORMAT_EXTENSION}"
        )
        list (APPEND PLIBSYS_FORMAT_FILES ${PLIBSYS_FORMAT_MATCHES})
endforeach()

# An in-source build generates this header alongside the library sources.
list (REMOVE_ITEM PLIBSYS_FORMAT_FILES "${PLIBSYS_FORMAT_SOURCE_DIR}/src/plibsysconfig.h")
list (SORT PLIBSYS_FORMAT_FILES)

set (PLIBSYS_FORMAT_ARGUMENTS -i)
if (PLIBSYS_FORMAT_CHECK)
        set (PLIBSYS_FORMAT_ARGUMENTS --dry-run --Werror)
endif()

set (PLIBSYS_FORMAT_FAILED OFF)

foreach (PLIBSYS_FORMAT_FILE ${PLIBSYS_FORMAT_FILES})
        execute_process (
                COMMAND "${PLIBSYS_FORMAT_EXECUTABLE}"
                        "--style=file:${PLIBSYS_FORMAT_SOURCE_DIR}/.clang-format"
                        --fail-on-incomplete-format ${PLIBSYS_FORMAT_ARGUMENTS}
                        "${PLIBSYS_FORMAT_FILE}"
                RESULT_VARIABLE PLIBSYS_FORMAT_RESULT
        )
        if (NOT PLIBSYS_FORMAT_RESULT STREQUAL "0")
                set (PLIBSYS_FORMAT_FAILED ON)
        endif()
endforeach()

if (PLIBSYS_FORMAT_FAILED)
        message (FATAL_ERROR "clang-format failed; see diagnostics above")
endif()

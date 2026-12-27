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

function (plibsys_detect_coverage result)
        if (PLIBSYS_C_COMPILER MATCHES "gcc|clang")
                set (COVERAGE_FLAG "--coverage")
        elseif (PLIBSYS_TARGET_OS STREQUAL sunos AND PLIBSYS_C_COMPILER STREQUAL sunpro)
                set (COVERAGE_FLAG "-xprofile=tcov")
        else()
                set (${result} "" PARENT_SCOPE)
                return()
        endif()

        message (STATUS "Checking whether compiler supports code coverage")

        set (PLIBSYS_SAVED_CMAKE_REQUIRED_FLAGS "${CMAKE_REQUIRED_FLAGS}")
        set (CMAKE_REQUIRED_FLAGS "${CMAKE_REQUIRED_FLAGS} ${COVERAGE_FLAG}")
        check_c_source_compiles (
                "int main (void) {
                        return 0;
                }"
                PLIBSYS_HAS_COVERAGE
        )
        set (CMAKE_REQUIRED_FLAGS "${PLIBSYS_SAVED_CMAKE_REQUIRED_FLAGS}")

        if (PLIBSYS_HAS_COVERAGE)
                message (STATUS "Checking whether compiler supports code coverage - yes")
                set (${result} "${COVERAGE_FLAG}" PARENT_SCOPE)
        else()
                message (STATUS "Checking whether compiler supports code coverage - no")
                set (${result} "" PARENT_SCOPE)
        endif()
endfunction (plibsys_detect_coverage)

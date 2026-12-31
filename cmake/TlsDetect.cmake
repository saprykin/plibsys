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

function (plibsys_detect_tls thread_model defs)
        set (P_TLS_DEFS "")

        if (thread_model STREQUAL posix)
                # Check for pthread_key_delete() call
                message (STATUS "Checking whether pthread_key_delete() presents")

                check_c_source_compiles (
                                         "#include <pthread.h>

                                         int main (void) {
                                                static pthread_key_t key;

                                                pthread_key_delete (key);
                                                return 0;
                                         }"
                                         PLIBSYS_HAS_PTHREAD_KEY_DELETE
                                        )

                if (PLIBSYS_HAS_PTHREAD_KEY_DELETE)
                        message (STATUS "Checking whether pthread_key_delete() presents - yes")
                        list (APPEND P_TLS_DEFS -DPLIBSYS_HAS_PTHREAD_KEY_DELETE)
                else()
                        message (STATUS "Checking whether pthread_key_delete() presents - no")
                endif()

                # Check for two-argument pthread_getspecific()
                message (STATUS "Checking whether pthread_getspecific() takes two arguments")

                check_c_source_compiles (
                                         "#include <pthread.h>

                                         int main (void) {
                                                static pthread_key_t key;
                                                void *val = 0;

                                                return pthread_getspecific (key, &val);
                                         }"
                                         PLIBSYS_HAS_PTHREAD_GETSPECIFIC_2ARGS
                                        )

                if (PLIBSYS_HAS_PTHREAD_GETSPECIFIC_2ARGS)
                        message (STATUS "Checking whether pthread_getspecific() takes two arguments - yes")
                        list (APPEND P_TLS_DEFS -DPLIBSYS_HAS_PTHREAD_GETSPECIFIC_2ARGS)
                else()
                        message (STATUS "Checking whether pthread_getspecific() takes two arguments - no")
                endif()
        elseif (thread_model STREQUAL solaris)
                # Check for thr_keydelete() call
                message (STATUS "Checking whether thr_keydelete() presents")

                check_c_source_compiles (
                                         "#include <thread.h>

                                         int main (void) {
                                                static thread_key_t key;

                                                thr_keydelete (key);
                                                return 0;
                                         }"
                                         PLIBSYS_HAS_THR_KEYDELETE
                                        )

                if (PLIBSYS_HAS_THR_KEYDELETE)
                        message (STATUS "Checking whether thr_keydelete() presents - yes")
                        list (APPEND P_TLS_DEFS -DPLIBSYS_HAS_THR_KEYDELETE)
                else()
                        message (STATUS "Checking whether thr_keydelete() presents - no")
                endif()
        elseif (thread_model STREQUAL atheos)
                # Check whether set_tld() returns int
                message (STATUS "Checking whether set_tld() returns int")

                check_c_source_compiles (
                                         "#include <atheos/tld.h>

                                         int main (void) {
                                                int rc = set_tld (0, (void *) 0);

                                                return rc;
                                         }"
                                         PLIBSYS_HAS_SET_TLD_INT
                                        )

                if (PLIBSYS_HAS_SET_TLD_INT)
                        message (STATUS "Checking whether set_tld() returns int - yes")
                        list (APPEND P_TLS_DEFS -DPLIBSYS_HAS_SET_TLD_INT)
                else()
                        message (STATUS "Checking whether set_tld() returns int - no")
                endif()
        endif()

        set (${defs} "${P_TLS_DEFS}" PARENT_SCOPE)
endfunction (plibsys_detect_tls)

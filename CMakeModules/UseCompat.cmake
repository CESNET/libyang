# - Use compat library providing various functions and macros that may be missing on some systems
# Once done this will define
#
# yangcompat - OBJECT library with the compat functions, carrying the "compat.h" include directory
#              and, on Windows, the POSIX header shims
#
# Author Michal Vasko <mvasko@cesnet.cz>
#  Copyright (c) 2021 CESNET, z.s.p.o.
#
# This source code is licensed under BSD 3-Clause License (the "License").
# You may not use this file except in compliance with the License.
# You may obtain a copy of the License at
#
#     https://opensource.org/licenses/BSD-3-Clause
#
include(CheckSymbolExists)
include(CheckFunctionExists)
include(CheckIncludeFile)
include(TestBigEndian)
include(CheckStructHasMember)

macro(USE_COMPAT)
    # compatibility checks
    list(APPEND CMAKE_REQUIRED_DEFINITIONS -D_POSIX_C_SOURCE=200809L)
    list(APPEND CMAKE_REQUIRED_DEFINITIONS -D_GNU_SOURCE)
    list(APPEND CMAKE_REQUIRED_DEFINITIONS -D__BSD_VISIBLE=1)
    list(APPEND CMAKE_REQUIRED_DEFINITIONS -D_DEFAULT_SOURCE)

    check_symbol_exists(vdprintf "stdio.h;stdarg.h" HAVE_VDPRINTF)
    check_symbol_exists(asprintf "stdio.h" HAVE_ASPRINTF)
    check_symbol_exists(vasprintf "stdio.h" HAVE_VASPRINTF)
    check_symbol_exists(getline "stdio.h" HAVE_GETLINE)

    check_symbol_exists(strndup "string.h" HAVE_STRNDUP)
    check_symbol_exists(strnstr "string.h" HAVE_STRNSTR)
    check_symbol_exists(strdupa "string.h" HAVE_STRDUPA)
    check_symbol_exists(strchrnul "string.h" HAVE_STRCHRNUL)

    check_symbol_exists(get_current_dir_name "unistd.h" HAVE_GET_CURRENT_DIR_NAME)

    set(CMAKE_THREAD_PREFER_PTHREAD TRUE)
    find_package(Threads REQUIRED)
    if(CMAKE_THREAD_LIBS_INIT)
        list(APPEND CMAKE_REQUIRED_LIBRARIES ${CMAKE_THREAD_LIBS_INIT})
    endif()
    check_function_exists(pthread_mutex_timedlock HAVE_PTHREAD_MUTEX_TIMEDLOCK)
    if(CMAKE_THREAD_LIBS_INIT)
        list(REMOVE_ITEM CMAKE_REQUIRED_LIBRARIES ${CMAKE_THREAD_LIBS_INIT})
    endif()

    test_big_endian(IS_BIG_ENDIAN)

    check_include_file("stdatomic.h" HAVE_STDATOMIC)

    check_symbol_exists(realpath "stdlib.h" HAVE_REALPATH)
    check_symbol_exists(localtime_r "time.h" HAVE_LOCALTIME_R)
    check_symbol_exists(gmtime_r "time.h" HAVE_GMTIME_R)
    check_function_exists(timegm HAVE_TIMEGM)
    check_symbol_exists(strptime "time.h" HAVE_STRPTIME)
    check_symbol_exists(mmap "sys/mman.h" HAVE_MMAP)
    check_symbol_exists(setenv "stdlib.h" HAVE_SETENV)

    check_include_file("alloca.h" HAVE_ALLOCA_H)

    check_include_file("byteswap.h" HAVE_BYTESWAP_H)

    check_struct_has_member("struct dirent" d_type "dirent.h" HAVE_DIRENT_D_TYPE)

    list(REMOVE_ITEM CMAKE_REQUIRED_DEFINITIONS -D_POSIX_C_SOURCE=200809L)
    list(REMOVE_ITEM CMAKE_REQUIRED_DEFINITIONS -D_GNU_SOURCE)
    list(REMOVE_ITEM CMAKE_REQUIRED_DEFINITIONS -D__BSD_VISIBLE=1)
    list(REMOVE_ITEM CMAKE_REQUIRED_DEFINITIONS -D_DEFAULT_SOURCE)

    # compat.h
    configure_file(${PROJECT_SOURCE_DIR}/compat/compat.h.in ${PROJECT_BINARY_DIR}/compat/compat.h @ONLY)

    # compat functions, hidden so that a shared library does not export them
    add_library(yangcompat OBJECT ${PROJECT_SOURCE_DIR}/compat/compat.c)
    if(NOT HAVE_STRPTIME)
        target_sources(yangcompat PRIVATE ${PROJECT_SOURCE_DIR}/compat/strptime.c)
    endif()
    target_include_directories(yangcompat PUBLIC ${PROJECT_BINARY_DIR}/compat)
    if(WIN32)
        # POSIX headers missing on Windows
        find_path(DIRENT_INCLUDE_DIR NAMES dirent.h REQUIRED)
        message(STATUS "Found <dirent.h> at ${DIRENT_INCLUDE_DIR}")
        target_include_directories(yangcompat PUBLIC ${PROJECT_SOURCE_DIR}/compat/posix-shims ${DIRENT_INCLUDE_DIR})
    endif()
    set_target_properties(yangcompat PROPERTIES POSITION_INDEPENDENT_CODE ON)
    if(NOT WIN32)
        set_target_properties(yangcompat PROPERTIES COMPILE_FLAGS "-fvisibility=hidden")
    endif()

    # the compat functions call pthread functions
    target_link_libraries(yangcompat PUBLIC Threads::Threads)
    if(WIN32)
        find_package(pthreads REQUIRED)
        target_link_libraries(yangcompat PUBLIC PThreads4W::PThreads4W)
    endif()
endmacro()

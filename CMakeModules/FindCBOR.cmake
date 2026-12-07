# Try to find libcbor
# Once done this will define
#
# Read-Only variables:
#  CBOR_FOUND - system has libcbor
#  CBOR_INCLUDE_DIR - the libcbor include directory
#  CBOR_LIBRARY - Link these to use libcbor
#  LibYANG::cbor - imported target of the library

find_path(CBOR_INCLUDE_DIR
    NAMES
        cbor.h
    PATHS
        /usr/include
        /usr/local/include
        /opt/local/include
        /sw/include
        ${CMAKE_INCLUDE_PATH}
        ${CMAKE_INSTALL_PREFIX}/include
)

find_library(CBOR_LIBRARY
    NAMES
        cbor
        libcbor
    PATHS
        /usr/lib
        /usr/lib64
        /usr/local/lib
        /usr/local/lib64
        /opt/local/lib
        /sw/lib
        ${CMAKE_LIBRARY_PATH}
        ${CMAKE_INSTALL_PREFIX}/lib
)

include(FindPackageHandleStandardArgs)
find_package_handle_standard_args(CBOR FOUND_VAR CBOR_FOUND REQUIRED_VARS CBOR_INCLUDE_DIR CBOR_LIBRARY)

# show the CBOR_INCLUDE_DIR and CBOR_LIBRARY variables only in the advanced view
mark_as_advanced(CBOR_INCLUDE_DIR CBOR_LIBRARY)

if(CBOR_FOUND AND NOT TARGET LibYANG::cbor)
    add_library(LibYANG::cbor UNKNOWN IMPORTED)
    set_target_properties(LibYANG::cbor PROPERTIES
        IMPORTED_LOCATION "${CBOR_LIBRARY}"
        INTERFACE_INCLUDE_DIRECTORIES "${CBOR_INCLUDE_DIR}")
endif()

# Generate the CMake config package of a project for the build tree and the installation
#
# gen_config_package(PKG_NAME PKG_VERSION [NO_EXPORT_TARGETS]
#                    [CONFIG_DEPENDENCIES <package> <version>...] [MODULE_DEPENDENCIES <package>...]
#                    [VARS <var> <value>...] [PATH_VARS <var> <build-path> <install-path>...])
#   PKG_NAME             package name, expects <PKG_NAME>Config.doc in the source root
#   PKG_VERSION          package version
#   NO_EXPORT_TARGETS    optional, the package has no targets, otherwise the <PKG_NAME>Targets export set is used
#   CONFIG_DEPENDENCIES  optional, dependencies with their minimal versions, found by their config
#   MODULE_DEPENDENCIES  optional, dependencies found by a find module, installed with the package unless CMake ships it
#   VARS                 optional, variables with the same value in the build tree and the installation
#   PATH_VARS            optional, paths with a different value in the build tree and the installation
#
# Each variable is set as <PKG_NAME>_<var>, its value escaped.
include(CMakePackageConfigHelpers)

# escape a value for a quoted argument of the generated config
function(gen_config_escape OUT VALUE)
    string(REPLACE "\\" "\\\\" VALUE "${VALUE}")
    string(REPLACE "\"" "\\\"" VALUE "${VALUE}")
    string(REPLACE "$" "\\$" VALUE "${VALUE}")
    set(${OUT} "${VALUE}" PARENT_SCOPE)
endfunction()

function(gen_config_package PKG_NAME PKG_VERSION)
    cmake_parse_arguments(PARSE_ARGV 2 PKG "NO_EXPORT_TARGETS" "" "CONFIG_DEPENDENCIES;MODULE_DEPENDENCIES;VARS;PATH_VARS")
    set(PKG_CMAKE_DIR ${CMAKE_INSTALL_LIBDIR}/cmake/${PKG_NAME})
    set(PKG_DOC ${PROJECT_SOURCE_DIR}/${PKG_NAME}Config.doc)
    set(PKG_TEMPLATE ${PROJECT_BINARY_DIR}/CMakeFiles/${PKG_NAME}Config.cmake.in)

    # the variables of the installed and the build tree config
    set(PKG_SET_INSTALL "")
    set(PKG_SET_BUILD "")
    while(PKG_VARS)
        list(GET PKG_VARS 0 PKG_VAR)
        list(GET PKG_VARS 1 PKG_VALUE)
        list(REMOVE_AT PKG_VARS 0 1)
        gen_config_escape(PKG_VALUE "${PKG_VALUE}")
        string(APPEND PKG_SET_INSTALL "set(${PKG_NAME}_${PKG_VAR} \"${PKG_VALUE}\")\n")
        string(APPEND PKG_SET_BUILD "set(${PKG_NAME}_${PKG_VAR} \"${PKG_VALUE}\")\n")
    endwhile()
    while(PKG_PATH_VARS)
        list(GET PKG_PATH_VARS 0 PKG_VAR)
        list(GET PKG_PATH_VARS 1 PKG_BUILD)
        list(GET PKG_PATH_VARS 2 PKG_INSTALL)
        list(REMOVE_AT PKG_PATH_VARS 0 1 2)
        gen_config_escape(PKG_BUILD "${PKG_BUILD}")
        gen_config_escape(PKG_INSTALL "${PKG_INSTALL}")
        if(NOT IS_ABSOLUTE "${PKG_INSTALL}")
            set(PKG_INSTALL "\${PACKAGE_PREFIX_DIR}/${PKG_INSTALL}")
        endif()
        string(APPEND PKG_SET_INSTALL "set(${PKG_NAME}_${PKG_VAR} \"${PKG_INSTALL}\")\n")
        string(APPEND PKG_SET_BUILD "set(${PKG_NAME}_${PKG_VAR} \"${PKG_BUILD}\")\n")
    endwhile()

    # the config template, the documentation header followed by the generated code
    file(READ ${PKG_DOC} PKG_CODE)
    string(APPEND PKG_CODE "\n# package helpers\n@PACKAGE_INIT@\n")
    if(PKG_SET_INSTALL)
        string(APPEND PKG_CODE "\n# package variables\n@PACKAGE_VARS@")
    endif()
    if(PKG_CONFIG_DEPENDENCIES OR PKG_MODULE_DEPENDENCIES)
        string(APPEND PKG_CODE "\n# dependencies\ninclude(CMakeFindDependencyMacro)\n")
        while(PKG_CONFIG_DEPENDENCIES)
            list(GET PKG_CONFIG_DEPENDENCIES 0 PKG_DEP)
            list(GET PKG_CONFIG_DEPENDENCIES 1 PKG_DEP_VERSION)
            list(REMOVE_AT PKG_CONFIG_DEPENDENCIES 0 1)
            string(APPEND PKG_CODE "find_dependency(${PKG_DEP} ${PKG_DEP_VERSION} CONFIG)\n")
        endwhile()
    endif()
    if(PKG_MODULE_DEPENDENCIES)
        # the dependencies are found by the find modules next to the config, the module path of the caller is kept
        string(APPEND PKG_CODE "set(_${PKG_NAME}_MODULE_PATH \${CMAKE_MODULE_PATH})\n")
        string(APPEND PKG_CODE "set(CMAKE_MODULE_PATH \"\${CMAKE_CURRENT_LIST_DIR}\" \${CMAKE_MODULE_PATH})\n")
        foreach(PKG_DEP IN LISTS PKG_MODULE_DEPENDENCIES)
            string(APPEND PKG_CODE "find_dependency(${PKG_DEP} MODULE)\n")
        endforeach()
        string(APPEND PKG_CODE "set(CMAKE_MODULE_PATH \${_${PKG_NAME}_MODULE_PATH})\n")
    endif()
    if(NOT PKG_NO_EXPORT_TARGETS)
        string(APPEND PKG_CODE "\n# targets\ninclude(\"\${CMAKE_CURRENT_LIST_DIR}/${PKG_NAME}Targets.cmake\")\n")
    endif()
    string(APPEND PKG_CODE "\nif(NOT ${PKG_NAME}_FIND_QUIETLY)\n")
    string(APPEND PKG_CODE "  if(${PKG_NAME}_FIND_VERSION)\n")
    string(APPEND PKG_CODE "    message(STATUS \"Found ${PKG_NAME} config: \${${PKG_NAME}_DIR} (found suitable version \\\"\${${PKG_NAME}_VERSION}\\\", minimum required is \\\"\${${PKG_NAME}_FIND_VERSION}\\\")\")\n")
    string(APPEND PKG_CODE "  else()\n")
    string(APPEND PKG_CODE "    message(STATUS \"Found ${PKG_NAME} config: \${${PKG_NAME}_DIR} (found suitable version \\\"\${${PKG_NAME}_VERSION}\\\")\")\n")
    string(APPEND PKG_CODE "  endif()\n")
    string(APPEND PKG_CODE "endif()\n")
    file(WRITE ${PKG_TEMPLATE} "${PKG_CODE}")

    # create the version file
    write_basic_package_version_file(${PROJECT_BINARY_DIR}/${PKG_NAME}ConfigVersion.cmake
        VERSION ${PKG_VERSION} COMPATIBILITY SameMajorVersion)
    install(FILES ${PROJECT_BINARY_DIR}/${PKG_NAME}ConfigVersion.cmake DESTINATION ${PKG_CMAKE_DIR})

    # the find modules of the dependencies, for the build tree and the installation
    foreach(PKG_DEP IN LISTS PKG_MODULE_DEPENDENCIES)
        set(PKG_MODULE ${PROJECT_SOURCE_DIR}/CMakeModules/Find${PKG_DEP}.cmake)
        if(EXISTS ${PKG_MODULE})
            configure_file(${PKG_MODULE} ${PROJECT_BINARY_DIR}/Find${PKG_DEP}.cmake COPYONLY)
            install(FILES ${PKG_MODULE} DESTINATION ${PKG_CMAKE_DIR})
        endif()
    endforeach()

    # the targets file, for the build tree and the installation
    if(NOT PKG_NO_EXPORT_TARGETS)
        export(EXPORT ${PKG_NAME}Targets NAMESPACE ${PKG_NAME}:: FILE ${PROJECT_BINARY_DIR}/${PKG_NAME}Targets.cmake)
        install(EXPORT ${PKG_NAME}Targets NAMESPACE ${PKG_NAME}:: DESTINATION ${PKG_CMAKE_DIR})
    endif()

    # the installed config, generated aside so that it does not replace the build tree one
    set(PACKAGE_VARS "${PKG_SET_INSTALL}")
    configure_package_config_file(${PKG_TEMPLATE} ${PROJECT_BINARY_DIR}/CMakeFiles/${PKG_NAME}Config.cmake
        INSTALL_DESTINATION ${PKG_CMAKE_DIR})
    install(FILES ${PROJECT_BINARY_DIR}/CMakeFiles/${PKG_NAME}Config.cmake DESTINATION ${PKG_CMAKE_DIR})

    # the build tree config, the build directory is both its location and its prefix
    set(PACKAGE_VARS "${PKG_SET_BUILD}")
    configure_package_config_file(${PKG_TEMPLATE} ${PROJECT_BINARY_DIR}/${PKG_NAME}Config.cmake
        INSTALL_DESTINATION ${PROJECT_BINARY_DIR} INSTALL_PREFIX ${PROJECT_BINARY_DIR})
endfunction()

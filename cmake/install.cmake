include(GNUInstallDirs)
include(CMakePackageConfigHelpers)

set(refql_config_dir "${CMAKE_INSTALL_LIBDIR}/cmake/refql")
set(refql_license_dir "${CMAKE_INSTALL_DATADIR}/licenses/refql")
install(FILES "${PROJECT_SOURCE_DIR}/LICENSE" DESTINATION "${refql_license_dir}")

# Each export can be loaded without discovering the other database.
function(refql_export group)
    install(TARGETS ${ARGN} EXPORT refql-${group}
        RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}"
        LIBRARY DESTINATION "${CMAKE_INSTALL_LIBDIR}"
        ARCHIVE DESTINATION "${CMAKE_INSTALL_LIBDIR}"
        INCLUDES DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}")
    install(EXPORT refql-${group} NAMESPACE refql:: DESTINATION "${refql_config_dir}")
endfunction()

set_target_properties(refql_reflection PROPERTIES EXPORT_NAME refql)
refql_export(common refql_reflection)
install(DIRECTORY include/refql DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}"
    PATTERN "sqlite" EXCLUDE PATTERN "sqlite.hpp" EXCLUDE
    PATTERN "postgres" EXCLUDE PATTERN "postgres.hpp" EXCLUDE)

foreach(backend IN ITEMS sqlite postgres)
    if(NOT TARGET refql_${backend})
        continue()
    endif()
    install(DIRECTORY include/refql/${backend} DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}/refql")
    install(FILES include/refql/${backend}.hpp DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}/refql")

    set(libraries refql_${backend})
    if(REFQL_INSTALL_MAPPING)
        # A normal build must produce every artifact named by cmake --install.
        set_property(TARGET refql_${backend}_mapping PROPERTY EXCLUDE_FROM_ALL FALSE)
        list(APPEND libraries refql_${backend}_mapping)
    endif()
    foreach(library IN LISTS libraries)
        string(REGEX REPLACE "^refql_" "" name "${library}")
        set_target_properties(${library} PROPERTIES EXPORT_NAME "${name}"
            VERSION "${PROJECT_VERSION}" SOVERSION "${PROJECT_VERSION}")
    endforeach()
    refql_export(${backend} ${libraries})
endforeach()

configure_package_config_file(cmake/refqlConfig.cmake.in
    "${CMAKE_CURRENT_BINARY_DIR}/refqlConfig.cmake" INSTALL_DESTINATION "${refql_config_dir}")
write_basic_package_version_file("${CMAKE_CURRENT_BINARY_DIR}/refqlConfigVersion.cmake"
    COMPATIBILITY ExactVersion)
install(FILES "${CMAKE_CURRENT_BINARY_DIR}/refqlConfig.cmake"
              "${CMAKE_CURRENT_BINARY_DIR}/refqlConfigVersion.cmake"
        DESTINATION "${refql_config_dir}")

if(BUILD_TESTING)
    add_subdirectory(tests/package)
endif()

if(PROJECT_IS_TOP_LEVEL)
    set(CPACK_GENERATOR TGZ)
    set(CPACK_PACKAGE_NAME refql)
    set(CPACK_RESOURCE_FILE_LICENSE "${PROJECT_SOURCE_DIR}/LICENSE")
    set(CPACK_PACKAGE_VERSION "${PROJECT_VERSION}")
    set(CPACK_PACKAGE_FILE_NAME "refql-${PROJECT_VERSION}-${CMAKE_SYSTEM_NAME}-${CMAKE_SYSTEM_PROCESSOR}")
    foreach(backend IN ITEMS sqlite postgres)
        if(TARGET refql_${backend})
            string(APPEND CPACK_PACKAGE_FILE_NAME "-${backend}")
        endif()
    endforeach()
    if(REFQL_BUILD_SQLITE OR REFQL_BUILD_POSTGRES)
        if(NOT REFQL_INSTALL_MAPPING)
            string(APPEND CPACK_PACKAGE_FILE_NAME "-drivers")
        endif()
        if(BUILD_SHARED_LIBS)
            string(APPEND CPACK_PACKAGE_FILE_NAME "-shared")
        else()
            string(APPEND CPACK_PACKAGE_FILE_NAME "-static")
        endif()
    else()
        string(APPEND CPACK_PACKAGE_FILE_NAME "-headers")
    endif()
    include(CPack)
endif()

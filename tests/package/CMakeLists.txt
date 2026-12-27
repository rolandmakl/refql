add_test(NAME package.relocated
    COMMAND "${CMAKE_COMMAND}"
        "-Dbuild=${PROJECT_BINARY_DIR}" "-Dconfig=$<CONFIG>"
        "-Dgenerator=${CMAKE_GENERATOR}" "-Dcxx=${CMAKE_CXX_COMPILER}"
        "-Dlicense_dir=${refql_license_dir}"
        "-Dreflection=${REFQL_BUILD_MAPPING}"
        "-Dversion=${PROJECT_VERSION}" "-Dsqlite=${REFQL_BUILD_SQLITE}"
        "-Dpostgres=${REFQL_BUILD_POSTGRES}" "-Dmapping=${REFQL_INSTALL_MAPPING}"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/verify.cmake")
set_tests_properties(package.relocated PROPERTIES LABELS package)

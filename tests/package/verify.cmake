cmake_minimum_required(VERSION 3.22)

# Keep the scratch directory inside this test's build tree even when
# someone invokes this script directly from another working directory.
if(NOT DEFINED build OR NOT EXISTS "${build}/refqlConfig.cmake")
    message(FATAL_ERROR "Expected a configured refql build with installation enabled")
endif()
set(work "${build}/tests/package/consumer-test")
file(REMOVE_RECURSE "${work}")
file(MAKE_DIRECTORY "${work}")
execute_process(COMMAND "${CMAKE_COMMAND}" --install "${build}" --config "${config}"
    --prefix "${work}/original" COMMAND_ERROR_IS_FATAL ANY)
file(RENAME "${work}/original" "${work}/moved prefix")
execute_process(COMMAND "${CMAKE_COMMAND}" -E compare_files
    "${CMAKE_CURRENT_LIST_DIR}/../../LICENSE" "${work}/moved prefix/${license_dir}/LICENSE"
    COMMAND_ERROR_IS_FATAL ANY)
file(COPY "${CMAKE_CURRENT_LIST_DIR}/consumer" DESTINATION "${work}")
execute_process(COMMAND "${CMAKE_COMMAND}" -G "${generator}"
    -S "${work}/consumer" -B "${work}/build" "-DCMAKE_CXX_COMPILER=${cxx}"
    "-DCMAKE_BUILD_TYPE=${config}" "-DCMAKE_PREFIX_PATH=${work}/moved prefix"
    "-DEXPECT_REFLECTION=${reflection}"
    "-DEXPECT_VERSION=${version}" "-DEXPECT_SQLITE=${sqlite}"
    "-DEXPECT_POSTGRES=${postgres}" "-DEXPECT_MAPPING=${mapping}"
    COMMAND_ERROR_IS_FATAL ANY)
execute_process(COMMAND "${CMAKE_COMMAND}" --build "${work}/build"
    --config "${config}" --parallel 2 COMMAND_ERROR_IS_FATAL ANY)
execute_process(COMMAND "${CMAKE_CTEST_COMMAND}" --test-dir "${work}/build"
    -C "${config}" --output-on-failure --no-tests=error COMMAND_ERROR_IS_FATAL ANY)

cmake_minimum_required(VERSION 3.20)
project(ProjectCompiler LANGUAGES CXX)
include(../Processors.cmake)
if(MSVC)
    set(CMAKE_MSVC_RUNTIME_LIBRARY MultiThreadedDLL)
endif()
get_filename_component(dir "${COMPILER}" DIRECTORY)
cova_compiler(project_covac "${ANNOTATIONS}" "${SDK}" "${HOST_STD}"
    "${dir}/${CMAKE_STATIC_LIBRARY_PREFIX}covac_core${CMAKE_STATIC_LIBRARY_SUFFIX}"
    "${dir}/${CMAKE_STATIC_LIBRARY_PREFIX}cova_syntax${CMAKE_STATIC_LIBRARY_SUFFIX}")
string(REPLACE "|" ";" HOST_INCLUDES "${ENCODED_DIRS}")
target_include_directories(project_covac PRIVATE ${HOST_INCLUDES})
set_target_properties(project_covac PROPERTIES OUTPUT_NAME covac
    RUNTIME_OUTPUT_DIRECTORY "$<1:${CMAKE_CURRENT_BINARY_DIR}>")

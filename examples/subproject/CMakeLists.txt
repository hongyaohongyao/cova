cmake_minimum_required(VERSION 3.20)
project(CovaGitSubproject LANGUAGES CXX)

# In a real application this path is e.g. "${PROJECT_SOURCE_DIR}/third_party/cova"
# and the directory is checked out via git submodule.
if(NOT COVA_SUBPROJECT_DIR)
    set(COVA_SUBPROJECT_DIR "${CMAKE_CURRENT_LIST_DIR}/../..")
endif()
add_subdirectory("${COVA_SUBPROJECT_DIR}" "${CMAKE_BINARY_DIR}/cova" EXCLUDE_FROM_ALL)

add_executable(subproject_app)
set_target_properties(subproject_app PROPERTIES
    CXX_STANDARD 11 CXX_STANDARD_REQUIRED YES CXX_EXTENSIONS OFF)
# This command depends on covac. Building subproject_app automatically builds
# covac first; annotation processors run only on the build host.
cova_target_sources(subproject_app ALLOW_ANNOTATIONS HOST_STD 11)

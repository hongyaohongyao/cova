cmake_minimum_required(VERSION 3.20)
project(CovaBatch LANGUAGES CXX)

if(NOT TARGET covac)
    add_subdirectory(../.. cova-toolchain EXCLUDE_FROM_ALL)
endif()
include(../../cmake/Cova.cmake)

add_executable(batch)
target_compile_features(batch PRIVATE cxx_std_11)
cova_target_sources(batch ALLOW_ANNOTATIONS)

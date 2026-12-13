cmake_minimum_required(VERSION 3.20)
project(CovaClient LANGUAGES CXX)

# This example doubles as a template for projects that vendor Cova.
add_subdirectory(../.. cova-toolchain EXCLUDE_FROM_ALL)
include(../../cmake/Cova.cmake)

add_executable(client)
target_compile_features(client PRIVATE cxx_std_11)
cova_target_sources(client)

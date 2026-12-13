cmake_minimum_required(VERSION 3.15)
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    project(CovaSDK VERSION 0.8.5 LANGUAGES CXX)
endif()

add_library(cova_sdk INTERFACE)
add_library(cova::sdk ALIAS cova_sdk)
target_compile_features(cova_sdk INTERFACE cxx_std_11)
target_include_directories(cova_sdk INTERFACE "${CMAKE_CURRENT_SOURCE_DIR}")

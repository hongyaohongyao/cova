cmake_minimum_required(VERSION 3.20)
project(Cova VERSION 2.0.0 LANGUAGES CXX)

# Cova can be checked out as a Git submodule and built with add_subdirectory().
# In a native build, the compiler is a regular target of the consumer build.
# In a cross build, covac MUST be a host executable, not a target executable.
option(COVA_TOOL_ONLY "Build only the covac compiler (used by host bootstrap)" OFF)

if(CMAKE_CROSSCOMPILING AND NOT COVA_TOOL_ONLY)
    include(ExternalProject)
    if(NOT COVA_HOST_CXX)
        find_program(COVA_HOST_CXX NAMES c++ clang++ g++)
    endif()
    if(NOT COVA_HOST_CXX)
        message(FATAL_ERROR
            "Cross compiling Cova requires a host compiler. Set COVA_HOST_CXX=/path/to/native/c++")
    endif()

    set(_cova_host_dir "${CMAKE_CURRENT_BINARY_DIR}/host-tools")
    set(_cova_host_exe "")
    if(CMAKE_HOST_WIN32)
        set(_cova_host_exe ".exe")
    endif()
    if(CMAKE_GENERATOR MATCHES "Visual Studio|Xcode|Multi-Config")
        set(_cova_host_binary "${_cova_host_dir}/Release/covac${_cova_host_exe}")
    else()
        set(_cova_host_binary "${_cova_host_dir}/covac${_cova_host_exe}")
    endif()

    ExternalProject_Add(cova_build_host_tool
        SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}"
        BINARY_DIR "${_cova_host_dir}"
        CMAKE_ARGS
            "-DCOVA_TOOL_ONLY:BOOL=ON"
            "-DCMAKE_CXX_COMPILER:FILEPATH=${COVA_HOST_CXX}"
            "-DCMAKE_BUILD_TYPE:STRING=Release"
        BUILD_COMMAND "${CMAKE_COMMAND}" --build <BINARY_DIR> --config Release --target covac
        INSTALL_COMMAND ""
        BUILD_BYPRODUCTS "${_cova_host_binary}"
        # Reinvoke the native build after Git submodule updates; its own
        # incremental compiler only rebuilds files whose inputs changed.
        BUILD_ALWAYS TRUE
        UPDATE_COMMAND ""
        # ExternalProject uses a fresh build tree with no target-platform toolchain.
    )
    add_executable(covac IMPORTED GLOBAL)
    set_target_properties(covac PROPERTIES IMPORTED_LOCATION "${_cova_host_binary}")
    add_dependencies(covac cova_build_host_tool)
else()
    enable_language(C)
    add_library(cova_syntax STATIC
        third_party/tree-sitter/src/lib.c grammar/src/parser.c grammar/src/scanner.c)
    target_include_directories(cova_syntax PRIVATE third_party/tree-sitter/src grammar/src
        PUBLIC third_party/tree-sitter/include)
    target_compile_features(cova_syntax PRIVATE c_std_11)
    if(MSVC)
        target_compile_options(cova_syntax PRIVATE /bigobj /utf-8)
    endif()
    add_executable(covac
        tools/covac/main.cpp
        tools/covac/Compiler.cpp
        tools/covac/dependency/Resolver.cpp
        tools/covac/split/Splitter.cpp
        tools/covac/processor/Plugin.cpp
        tools/covac/processor/Execute.cpp
        tools/covac/processor/Apply.cpp
        tools/covac/dependency/Planner.cpp
        tools/covac/emit/Projection.cpp
        tools/covac/emit/Emitter.cpp
        tools/covac/emit/FileWriter.cpp
        tools/covac/syntax/Bindings.cpp
        tools/covac/syntax/Parser.cpp
    )
    target_include_directories(covac PRIVATE tools/covac)
    target_compile_features(covac PRIVATE cxx_std_20)
    set_target_properties(covac PROPERTIES CXX_EXTENSIONS OFF)
    target_link_libraries(covac PRIVATE cova_syntax)
    if(MSVC)
        target_compile_options(covac PRIVATE /W4 /utf-8 /permissive-)
    else()
        target_compile_options(covac PRIVATE -Wall -Wextra -Wpedantic)
    endif()
    include(cmake/Processors.cmake)
    target_link_libraries(covac PRIVATE ${CMAKE_DL_LIBS})
    if(COVA_ANNOTATION_ROOT)
        cova_processors(processors "${COVA_ANNOTATION_ROOT}" "${CMAKE_CURRENT_SOURCE_DIR}/tools/covac/processor" 17)
    endif()

endif()

if(NOT COVA_TOOL_ONLY)
    add_library(cova_sdk INTERFACE)
    add_library(cova::sdk ALIAS cova_sdk)
    target_compile_features(cova_sdk INTERFACE cxx_std_11)
    target_include_directories(cova_sdk INTERFACE "${CMAKE_CURRENT_SOURCE_DIR}/tools/covac/processor")
    include(cmake/Cova.cmake)
endif()
option(COVA_GAME "Build the mixed and processor demos" OFF)
if(COVA_GAME AND NOT COVA_TOOL_ONLY)
    add_executable(game)
    target_compile_features(game PRIVATE cxx_std_11)
    cova_target_sources(game ALLOW_ANNOTATIONS)
    add_subdirectory(examples/batch)
    add_subdirectory(examples/dictionary)
    add_subdirectory(examples/inheritance)
    add_subdirectory(examples/type_ref)
    add_subdirectory(examples/alias_annotation)
endif()

if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR AND NOT COVA_TOOL_ONLY)
    include(CTest)
    if(BUILD_TESTING)
        if(COVA_GAME)
            add_test(NAME game COMMAND game)
            add_test(NAME batch COMMAND batch)
            add_test(NAME dictionary_demo COMMAND dictionary_demo)
            add_test(NAME inheritance_demo COMMAND inheritance_demo)
            add_test(NAME type_ref_demo COMMAND type_ref_demo)
            add_test(NAME alias_annotation_demo COMMAND alias_annotation_demo)
            if(NOT CMAKE_CROSSCOMPILING)
                function(cova_sdk_test name standard)
                    add_executable(${name} tests/native_sdk.cpp)
                    target_link_libraries(${name} PRIVATE cova::sdk)
                    set_target_properties(${name} PROPERTIES CXX_STANDARD ${standard}
                        CXX_STANDARD_REQUIRED YES CXX_EXTENSIONS OFF)
                    if(NOT MSVC)
                        target_compile_options(${name} PRIVATE -pedantic-errors)
                    endif()
                    add_test(NAME ${name} COMMAND ${name})
                endfunction()
                cova_sdk_test(native_sdk 14)
                cova_sdk_test(native_sdk_11 11)
                add_executable(cpp_grammar_test tests/cpp_grammar.cpp)
                target_link_libraries(cpp_grammar_test PRIVATE cova_syntax)
                target_compile_features(cpp_grammar_test PRIVATE cxx_std_11)
                if(MSVC)
                    target_compile_options(cpp_grammar_test PRIVATE /utf-8)
                endif()
                add_test(NAME cpp_grammar_test COMMAND cpp_grammar_test)
                add_executable(source_span_test tests/source_span.cpp)
                target_link_libraries(source_span_test PRIVATE cova::sdk)
                set_target_properties(source_span_test PROPERTIES CXX_STANDARD 11 CXX_STANDARD_REQUIRED YES CXX_EXTENSIONS OFF)
                add_test(NAME source_span_test COMMAND source_span_test)
            endif()
        endif()
        find_package(Python3 3.9 QUIET COMPONENTS Interpreter)
        if(Python3_Interpreter_FOUND AND NOT CMAKE_CROSSCOMPILING)
            add_test(NAME documented_examples COMMAND "${Python3_EXECUTABLE}"
                    "${CMAKE_CURRENT_SOURCE_DIR}/tests/examples.py" $<TARGET_FILE:covac> "${CMAKE_CXX_COMPILER}")
            add_test(NAME integration COMMAND "${Python3_EXECUTABLE}"
                    "${CMAKE_CURRENT_SOURCE_DIR}/tests/test.py" $<TARGET_FILE:covac> "${CMAKE_CXX_COMPILER}")
            if(CMAKE_GENERATOR STREQUAL "Ninja" OR CMAKE_GENERATOR STREQUAL "Unix Makefiles")
                add_test(NAME processor_build COMMAND "${Python3_EXECUTABLE}"
                    "${CMAKE_CURRENT_SOURCE_DIR}/tests/processor_build.py" "${CMAKE_COMMAND}"
                    "${CMAKE_GENERATOR}" $<TARGET_FILE:covac> "${CMAKE_CXX_COMPILER}")
            endif()
        endif()
    endif()
endif()
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR AND NOT COVA_TOOL_ONLY)
    install(TARGETS covac RUNTIME DESTINATION bin)
    install(FILES cmake/Processors.cmake cmake/CheckProcessors.cmake cmake/PluginEntry.cpp DESTINATION share/cova/cmake)
    install(DIRECTORY tools/covac/processor/ DESTINATION share/cova/tools/covac/processor
            FILES_MATCHING PATTERN "*.hpp" PATTERN "host" EXCLUDE)
    install(FILES cmake/host/CMakeLists.txt DESTINATION share/cova/cmake/host)
    install(FILES cmake/Cova.cmake DESTINATION share/cova/cmake)
endif()

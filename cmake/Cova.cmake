include_guard(GLOBAL)
include("${CMAKE_CURRENT_LIST_DIR}/Processors.cmake")

# cova_target_sources(my_app [ROOT src/cova] [CPP_ROOT src/cpp] [NO_AUTO_CPP] [ALLOW_ANNOTATIONS]
#     [ANNOTATION_ROOT src/annotation] [ANNOTATION_INCLUDE_DIRS host-extra ...]
#     [INCLUDE_DIRS extra ...] [DEPENDS extra-inputs ...]
#     [HOST_COVAC /path/to/covac] [HOST_CXX /path/to/c++] [HOST_STD 11|14|17|20] [SDK include_root])
#
# Each call owns one output tree. DEPENDS lists inputs read by native
# annotation code, e.g. a schema or headers outside the annotation SDK.
function(cova_target_sources target)
    cmake_parse_arguments(PARSE_ARGV 1 ARG "ALLOW_ANNOTATIONS;NO_AUTO_CPP"
        "ROOT;CPP_ROOT;ANNOTATION_ROOT;HOST_COVAC;HOST_CXX;HOST_STD;SDK"
        "INCLUDE_DIRS;ANNOTATION_INCLUDE_DIRS;DEPENDS")
    if(NOT TARGET "${target}" OR
       ARG_UNPARSED_ARGUMENTS OR ARG_KEYWORDS_MISSING_VALUES)
        message(FATAL_ERROR
            "cova_target_sources requires an existing target. "
            "Check arguments: ${ARG_UNPARSED_ARGUMENTS} ${ARG_KEYWORDS_MISSING_VALUES}")
    endif()

    if(NOT ARG_ROOT)
        set(ARG_ROOT "src/cova")
    endif()
    get_filename_component(root "${ARG_ROOT}" ABSOLUTE)
    get_filename_component(root_name "${root}" NAME)
    if(IS_DIRECTORY "${root}/src/cova")
        set(root "${root}/src/cova")
    elseif(root_name STREQUAL "src" AND IS_DIRECTORY "${root}/cova")
        set(root "${root}/cova")
    endif()
    get_filename_component(root_name "${root}" NAME)
    if(ARG_CPP_ROOT)
        get_filename_component(native "${ARG_CPP_ROOT}" ABSOLUTE)
    elseif(root_name STREQUAL "cova")
        get_filename_component(native "${root}/../cpp" ABSOLUTE)
    else()
        set(native "")
    endif()
    set(out "${CMAKE_CURRENT_BINARY_DIR}/cova-gen/${target}")
    if(ARG_SDK)
        get_filename_component(sdk "${ARG_SDK}" ABSOLUTE)
    else()
        get_filename_component(sdk "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../tools/covac/processor" ABSOLUTE)
    endif()

    if(ARG_HOST_COVAC)
        get_filename_component(tool "${ARG_HOST_COVAC}" ABSOLUTE)
        set(tool_dep "${tool}")
    elseif(TARGET covac)
        # Native: covac is a normal C++ target. Cross: an imported host
        # executable built in a separate native toolchain build tree.
        set(tool "$<TARGET_FILE:covac>")
        set(tool_dep covac)
    else()
        message(FATAL_ERROR "Add the Cova subproject first or supply HOST_COVAC")
    endif()
    if(NOT ARG_HOST_CXX AND CMAKE_CROSSCOMPILING AND COVA_HOST_CXX)
        set(ARG_HOST_CXX "${COVA_HOST_CXX}")
    endif()
    if(NOT ARG_HOST_CXX AND CMAKE_CROSSCOMPILING AND ARG_ALLOW_ANNOTATIONS)
        message(FATAL_ERROR "Cross builds with annotations require a native HOST_CXX")
    endif()

    set(options)
    if(DEFINED ARG_HOST_STD)
        if(NOT ARG_HOST_STD MATCHES "^(11|14|17|20)$")
            message(FATAL_ERROR "HOST_STD must be 11, 14, 17 or 20")
        endif()
    else()
        set(ARG_HOST_STD 14)
    endif()
    file(GLOB_RECURSE sdk_headers CONFIGURE_DEPENDS "${sdk}/*.hpp")
    if(ARG_ALLOW_ANNOTATIONS)
        list(APPEND options --allow-annotations)
    endif()
    if(NOT ARG_HOST_CXX)
        set(ARG_HOST_CXX "${CMAKE_CXX_COMPILER}")
    endif()
    target_include_directories(${target} PUBLIC "$<BUILD_INTERFACE:${out}/include>")
    # Both language roots share the same header search namespace. Only the
    # native compiler sees the generated target code.
    set(native_headers)
    if(native AND IS_DIRECTORY "${native}")
        list(PREPEND ARG_INCLUDE_DIRS "${native}")
        if(NOT ARG_NO_AUTO_CPP)
            file(GLOB_RECURSE native_sources CONFIGURE_DEPENDS
                "${native}/*.cpp" "${native}/*.cc" "${native}/*.cxx")
            if(native_sources)
                target_sources(${target} PRIVATE ${native_sources})
            endif()
        endif()
        file(GLOB_RECURSE native_headers CONFIGURE_DEPENDS
             "${native}/*.hpp" "${native}/*.h" "${native}/*.hxx" "${native}/*.hh")
    endif()
    foreach(dir IN LISTS ARG_INCLUDE_DIRS)
        get_filename_component(path "${dir}" ABSOLUTE)
        list(APPEND options -I "${path}")
        target_include_directories(${target} PUBLIC "$<BUILD_INTERFACE:${path}>")
    endforeach()

    # Changes to host inputs invalidate generation. They never become target
    # sources, public include paths, or per-file .cpp/.hpp byproducts.
    set(annotation_inputs)
    set(processors)
    set(named_bundle FALSE)
    set(annotation_dir "")
    if(ARG_ANNOTATION_ROOT)
        get_filename_component(annotation_dir "${ARG_ANNOTATION_ROOT}" ABSOLUTE)
        if(NOT IS_DIRECTORY "${annotation_dir}")
            message(FATAL_ERROR "Missing annotation directory: ${annotation_dir}")
        endif()
    elseif(root_name STREQUAL "cova")
        get_filename_component(annotation_dir "${root}/../annotation" ABSOLUTE)
    endif()
    if(annotation_dir)
        # Register even when absent, so adding the first host source triggers a rescan.
        file(GLOB_RECURSE obsolete CONFIGURE_DEPENDS "${annotation_dir}/*.cova")
        if(obsolete)
            message(FATAL_ERROR "Processor sources must be native .cpp files: ${obsolete}")
        endif()
        file(GLOB_RECURSE annotation_sources CONFIGURE_DEPENDS "${annotation_dir}/*.cpp")
        file(GLOB_RECURSE processors CONFIGURE_DEPENDS "${annotation_dir}/processors/*.cpp")
        if(processors)
            list(REMOVE_ITEM annotation_sources ${processors})
        endif()
        file(GLOB_RECURSE annotation_inputs CONFIGURE_DEPENDS
            "${annotation_dir}/*.hpp"
            "${annotation_dir}/*.h" "${annotation_dir}/*.hh"
            "${annotation_dir}/*.hxx" "${annotation_dir}/*.inc")
        list(APPEND annotation_inputs ${annotation_sources})
        # Keep a stable, possibly empty entry while host sources exist.
        if(ARG_ALLOW_ANNOTATIONS AND annotation_sources)
            set(named_bundle TRUE)
            list(APPEND options --named-bundle)
        endif()
        if(processors)
            list(APPEND annotation_inputs ${processors})
            list(APPEND options --processor-bundles)
        endif()
        if(IS_DIRECTORY "${annotation_dir}")
            # Pass the exact build inputs to covac, including an empty list.
            # A file keeps large annotation trees off the command line.
            set(host_sources ${annotation_sources} ${processors})
            list(JOIN host_sources "\n" host_files)
            set(host_list "${out}.annotation-files")
            file(CONFIGURE OUTPUT "${host_list}" CONTENT "@host_files@\n" @ONLY NEWLINE_STYLE UNIX)
            list(APPEND annotation_inputs "${host_list}")
            list(APPEND options --annotation-root "${annotation_dir}" --annotation-list "${host_list}")
        endif()
    endif()
    set(host_includes)
    foreach(dir IN LISTS ARG_ANNOTATION_INCLUDE_DIRS)
        get_filename_component(path "${dir}" ABSOLUTE)
        list(APPEND host_includes "${path}")
    endforeach()

    file(GLOB_RECURSE inputs CONFIGURE_DEPENDS "${root}/*.cova")
    if(annotation_inputs)
        list(REMOVE_ITEM inputs ${annotation_inputs})
    endif()
    if(NOT inputs)
        message(FATAL_ERROR "No .cova inputs under ${root}")
    endif()
    set(cpp)
    set(headers)
    if(named_bundle)
        list(APPEND cpp "${out}/processor-units.cxx")
    endif()
    if(processors OR named_bundle)
        list(APPEND headers "${out}/include/detail/cova.generated.hpp")
    endif()
    foreach(input IN LISTS inputs)
        file(RELATIVE_PATH rel "${root}" "${input}")
        string(REGEX REPLACE "[.]cova$" "" stem "${rel}")
        list(APPEND cpp "${out}/src/${stem}.cpp")
        list(APPEND headers "${out}/include/${stem}.hpp"
                            "${out}/include/${stem}.fwd.hpp")
    endforeach()

    # Each legacy .cpp processor owns one stable target-side entry. It includes
    # only its dynamically named virtual units, never the processor itself.
    foreach(processor IN LISTS processors)
        file(RELATIVE_PATH entry "${annotation_dir}/processors" "${processor}")
        list(APPEND cpp "${out}/processor-units/${entry}")
    endforeach()

    # The manifest changes even when an input disappears or an older file
    # is added. file(CONFIGURE) preserves its timestamp on no-op configures.
    set(manifest "${out}.inputs")
    set(stamp "${out}.stamp")
    set(spec "${root}\n${tool}\n${options}\n${inputs}\n${ARG_DEPENDS}\n${native_headers}\n${annotation_inputs}\n${sdk_headers}\n")
    file(CONFIGURE OUTPUT "${manifest}" CONTENT "@spec@" @ONLY)
    if(ARG_ALLOW_ANNOTATIONS AND host_sources)
        set(plugin "${target}_processors")
        if(CMAKE_CROSSCOMPILING OR NOT ARG_HOST_CXX STREQUAL CMAKE_CXX_COMPILER)
            # A target compiler cannot build a module for the build host.
            include(ExternalProject)
            set(dir "${out}/compiler/build")
            set(suffix .so)
            if(CMAKE_HOST_WIN32)
                set(suffix .dll)
            endif()
            string(REPLACE ";" "|" dirs "${host_includes}")
            ExternalProject_Add(${plugin}
                SOURCE_DIR "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/host" BINARY_DIR "${dir}"
                CMAKE_ARGS "-DCMAKE_CXX_COMPILER=${ARG_HOST_CXX}" "-DANNOTATIONS=${annotation_dir}"
                    "-DSDK=${sdk}" "-DHOST_STD=${ARG_HOST_STD}" "-DENCODED_DIRS=${dirs}"
                BUILD_ALWAYS YES INSTALL_COMMAND "" BUILD_BYPRODUCTS "${dir}/processors${suffix}")
            list(APPEND tool_dep "${plugin}" "${dir}/processors${suffix}")
            list(APPEND options --processors "${dir}/processors${suffix}")
        else()
            cova_processors("${plugin}" "${annotation_dir}" "${sdk}" "${ARG_HOST_STD}")
            target_include_directories("${plugin}" PRIVATE ${host_includes})
            if(MSVC AND ARG_HOST_COVAC)
                set_property(TARGET "${plugin}" PROPERTY MSVC_RUNTIME_LIBRARY MultiThreadedDLL)
            endif()
            list(APPEND tool_dep "${plugin}")
            list(APPEND options --processors "$<TARGET_FILE:${plugin}>")
        endif()
    endif()
    add_custom_command(OUTPUT "${stamp}"
        BYPRODUCTS ${cpp} ${headers}
        COMMAND "${tool}" transpile "${root}" -o "${out}" --fixed-cpp-outputs ${options}
        COMMAND "${CMAKE_COMMAND}" -E touch "${stamp}"
        DEPENDS ${tool_dep} ${inputs} ${annotation_inputs} ${native_headers} "${manifest}" ${sdk_headers}
                "${CMAKE_CURRENT_FUNCTION_LIST_FILE}" ${ARG_DEPENDS}
        COMMENT "Generating Cova headers and C++ for ${target}"
        VERBATIM)
    add_custom_target(${target}_cova_generate DEPENDS "${stamp}")
    add_dependencies(${target} ${target}_cova_generate)
    target_sources(${target} PRIVATE ${cpp})
endfunction()

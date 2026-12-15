# Inputs are native C++ files only. A change to a business unit never relinks covac.
function(cova_compiler target root sdk standard)
    set(files)
    if(COVA_PROCESSOR_MANIFEST)
        file(STRINGS "${COVA_PROCESSOR_MANIFEST}" entries)
        foreach(entry IN LISTS entries)
            if(NOT entry)
                continue()
            endif()
            get_filename_component(path "${entry}" REALPATH BASE_DIR "${root}")
            file(RELATIVE_PATH rel "${root}" "${path}")
            if(rel MATCHES "^[.][.]/" OR NOT rel MATCHES "[.]cpp$")
                message(FATAL_ERROR "invalid annotation input: ${entry}")
            endif()
            list(APPEND files "${rel}")
        endforeach()
        list(SORT files)
    elseif(root AND IS_DIRECTORY "${root}")
        file(GLOB_RECURSE files CONFIGURE_DEPENDS RELATIVE "${root}" "${root}/*.cpp")
        list(SORT files)
    endif()
    set(dir "${CMAKE_CURRENT_BINARY_DIR}/${target}-processors")
    set(sources)
    set(names "")
    set(index 0)
    foreach(file IN LISTS files)
        math(EXPR index "${index}+1")
        string(APPEND names "\"${file}\",")
        set(code "#define COVA_SOURCE_INDEX ${index}\n#include <annotation.hpp>\n")
        if(file MATCHES "^processors/")
            string(APPEND code "static void process(cova::Context&);\n")
        endif()
        string(APPEND code "#include \"${root}/${file}\"\n")
        if(file MATCHES "^processors/")
            string(APPEND code "static const ::cova::detail::Registration native_entry(${index}, \"${file}\", &process);\n")
        endif()
        file(CONFIGURE OUTPUT "${dir}/${index}.cpp" CONTENT "${code}" @ONLY)
        list(APPEND sources "${dir}/${index}.cpp")
    endforeach()
    file(CONFIGURE OUTPUT "${dir}/entry.cpp" CONTENT
"#include <cstddef>
namespace covac {
std::size_t linked_count() { return ${index}; }
const char* linked_file(std::size_t i) {
    static const char* files[] = {${names}nullptr};
    return files[i];
}
}
int covac_main(int, char**);
int main(int argc, char** argv) { return covac_main(argc, argv); }
" @ONLY)
    add_executable(${target} "${dir}/entry.cpp" ${sources})
    target_include_directories(${target} PRIVATE "${sdk}" "${root}")
    target_link_libraries(${target} PRIVATE ${ARGN})
    set_target_properties(${target} PROPERTIES CXX_STANDARD "${standard}" CXX_STANDARD_REQUIRED YES CXX_EXTENSIONS NO)
    if(MSVC)
        target_compile_options(${target} PRIVATE /utf-8 /bigobj /EHsc)
    endif()
endfunction()

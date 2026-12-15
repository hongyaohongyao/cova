#pragma once
#include "annotation.hpp"

// The entry point uses C linkage. Context callbacks require the same C++ SDK,
// STL ABI and shared runtime. Check the tag before inspecting the registry.
#define COVA_STR_I(x) #x
#define COVA_STR(x) COVA_STR_I(x)
namespace cova { namespace plugin {
static const char abi[] = "cova-sdk-1/"
#if defined(_MSC_VER)
    "msvc-" COVA_STR(_MSC_VER) "/" COVA_STR(_ITERATOR_DEBUG_LEVEL)
#if defined(_DLL) && !defined(_DEBUG)
    "/MD"
#elif defined(_DLL)
    "/MDd"
#else
#error "Cova plugins require a shared MSVC runtime"
#endif
#elif defined(_LIBCPP_VERSION)
    "libcpp-" COVA_STR(_LIBCPP_ABI_VERSION)
#elif defined(__GLIBCXX__)
    "libstdcpp-" COVA_STR(_GLIBCXX_USE_CXX11_ABI)
#ifdef _GLIBCXX_DEBUG
    "/debug"
#endif
#else
#error "Unsupported Cova plugin ABI"
#endif
    ;
struct Table {
    const char* abi;
    const char* const* files;
    std::size_t count;
    const detail::ProcessorEntry* entries;
    std::size_t size;
};
using Query = const Table* (*)();
} }
#undef COVA_STR_I
#undef COVA_STR

#ifdef COVA_PLUGIN_ENTRY
#ifdef _WIN32
#define COVA_EXPORT __declspec(dllexport)
#else
#define COVA_EXPORT __attribute__((visibility("default")))
#endif
extern "C" COVA_EXPORT const cova::plugin::Table* cova_processors_v1() {
    static const char* files[] = {COVA_PLUGIN_ENTRY nullptr};
    const auto& entries = cova::detail::entries();
    static const cova::plugin::Table table = {
        cova::plugin::abi, files, sizeof(files)/sizeof(files[0])-1, entries.data(), entries.size()
    };
    return &table;
}
#undef COVA_EXPORT
#endif

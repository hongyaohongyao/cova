#include "Compiler.hpp"
#include "processor/Plugin.hpp"
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <dlfcn.h>
#endif

namespace covac {
void load_processors(const fs::path& path, const fs::path& root, const Options& opt) {
    // One project per CLI process. Keep the library mapped until process exit:
    // callbacks and static destructors may still refer to its code.
#ifdef _WIN32
    auto module = LoadLibraryExW(path.c_str(), nullptr,
        LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
    if (!module) error(path.string(), "cannot load processor library: " + std::to_string(GetLastError()));
    auto query = reinterpret_cast<cova::plugin::Query>(GetProcAddress(module, "cova_processors_v1"));
#else
    auto module = dlopen(path.c_str(), RTLD_NOW | RTLD_LOCAL);
    if (!module) error(path.string(), dlerror());
    auto query = reinterpret_cast<cova::plugin::Query>(dlsym(module, "cova_processors_v1"));
#endif
    if (!query) error(path.string(), "missing cova_processors_v1");
    const auto* plugin = query();
    if (!plugin || !plugin->abi || string(plugin->abi) != cova::plugin::abi)
        error(path.string(), "incompatible Processor SDK or C++ runtime");
    if (plugin->count != opt.processors.size())
        error(path.string(), "processor file count changed: rebuild plugin");
    for (size_t i=0; i<plugin->count; ++i)
        if (opt.processors[i].lexically_relative(root).generic_string() != plugin->files[i])
            error(path.string(), "processor list changed: rebuild plugin");
    for (size_t i=0; i<plugin->size; ++i) {
        const auto& entry = plugin->entries[i];
        if (!entry.source || entry.source > plugin->count || !entry.invoke || !entry.role)
            error(path.string(), "invalid processor registration");
        cova::detail::entries().push_back(entry);
    }
}
} // namespace covac

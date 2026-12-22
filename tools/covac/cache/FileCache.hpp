#pragma once
#include "cache/Archive.hpp"
#include <fstream>
#include <iostream>
#include <cstdlib>
#include <sstream>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace covac::cache {
inline fs::path compiler_path(fs::path exe) {
#ifdef _WIN32
    std::wstring path(32768, L'\0');
    auto n = GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size()));
    if (!n || n == path.size()) return {};
    path.resize(n);
    return path;
#else
    constexpr char separator = ':';
    if (exe.has_parent_path()) return fs::canonical(exe);
    if (auto path = std::getenv("PATH")) {
        std::istringstream entries(path);
        for (string dir; std::getline(entries, dir, separator);)
            if (fs::is_regular_file(fs::path(dir) / exe)) return fs::canonical(fs::path(dir) / exe);
    }
    return fs::canonical(exe);
#endif
}
inline string stamp(const fs::path &path) {
    return path.generic_string() + '\0' + std::to_string(fs::last_write_time(path).time_since_epoch().count())
         + ":" + std::to_string(fs::file_size(path)) + '\n';
}
// Check only serialized payload integrity. Source freshness uses metadata exclusively.
inline uint64_t checksum(std::string_view bytes) {
    uint64_t a = 0, b = 0;
    while (bytes.size() >= sizeof(uint64_t)) {
        uint64_t word;
        std::memcpy(&word, bytes.data(), sizeof word);
        a += word;
        b += a;
        bytes.remove_prefix(sizeof word);
    }
    for (unsigned char c : bytes) { a += c; b += a; }
    return a ^ ((b << 17) | (b >> 47));
}

class FileCache {
    const fs::path root;
    string build;
    std::set<fs::path> live;
    size_t hits = 0;
    // The marker identifies files owned by covac. The executable stamp invalidates builds.
    static constexpr std::string_view magic = "covac-cache\n";

    static bool owns(const fs::path &path) {
        std::ifstream in(path, std::ios::binary);
        char line[64];
        if (!in.getline(line, sizeof line) || in.eof()) return false;
        std::string_view header(line, static_cast<size_t>(in.gcount()) - 1);
        if (header == magic.substr(0, magic.size() - 1)) return true;

        // Accept old numbered headers for replacement and pruning only.
        constexpr std::string_view legacy = "covac-cache-";
        if (!header.starts_with(legacy)) return false;
        header.remove_prefix(legacy.size());
        return !header.empty() && header.find_first_not_of("0123456789") == std::string_view::npos;
    }

    bool load(Project &p, const fs::path &path, const string &key, const string &file,
              const string &source, size_t first) {
        std::ifstream in(path, std::ios::binary);
        string header(key.size(), '\0');
        uint64_t sum, size;
        if (!in.read(header.data(), header.size()) || header != key ||
            !in.read(reinterpret_cast<char *>(&size), sizeof size) ||
            !in.read(reinterpret_cast<char *>(&sum), sizeof sum) ||
            size != fs::file_size(path) - key.size() - sizeof size - sizeof sum) return false;
        string data(size, '\0');
        if (!in.read(data.data(), size) || sum != checksum(data)) return false;
        auto &doc = p.sources.emplace_back();
        doc.source = source;
        if (p.deferred) {
            p.bindings.emplace_back(doc, file);
            p.syntax_snapshots.emplace_back();
        }
        try {
            Archive<true> restore(data, p, first);
        } catch (const std::exception &) {
            p.decls.resize(first);
            p.units.back() = Unit{p.units.back().rel};
            if (p.deferred) {
                p.bindings.pop_back();
                p.syntax_snapshots.pop_back();
            }
            p.sources.pop_back();
            return false;
        }
        return true;
    }
    void save(Project &p, const fs::path &path, const string &key, size_t first) {
        string data;
        Archive<false> serialize(data, p, first);
        uint64_t size = data.size(), sum = checksum(data);
        fs::create_directories(path.parent_path());
        if (fs::exists(path) && !owns(path)) return;
        std::ofstream out(path, std::ios::binary);
        out.write(key.data(), key.size());
        out.write(reinterpret_cast<const char *>(&size), sizeof size);
        out.write(reinterpret_cast<const char *>(&sum), sizeof sum);
        out.write(data.data(), data.size());
    }
public:
    FileCache(const fs::path &out, const char *exe, bool deferred) : root(out / ".covac-cache") {
        try {
            build = string(magic) + stamp(compiler_path(exe)) + (deferred ? "sdk\n" : "direct\n");
        } catch (const fs::filesystem_error &) {} // Unidentifiable executable: parse without caching.
    }
    void parse(Project &p, const fs::path &source, const string &text, const string &version) {
        const auto first = p.decls.size();
        const auto path = root / (p.units.back().rel + ".bin");
        const auto file = source.generic_string();
        const auto key = build + version;
        live.insert(path);
        std::error_code ec;
        const bool safe = !build.empty() && fs::weakly_canonical(path, ec) == path && !ec && !fs::is_symlink(path, ec);
        if (safe && load(p, path, key, file, text, first)) {
            ++hits;
        } else {
            parse_source(p, p.units.size()-1, text, file, Input::business);
            if (safe && stamp(source) == version) {
                try { save(p, path, key, first); }
                catch (const fs::filesystem_error &) {}
            }
        }
        p.index_types(first);
    }
    void finish() const {
        std::cout << "covac cache: " << hits << " hit, " << live.size()-hits << " miss\n";
        std::error_code ec;
        if (fs::weakly_canonical(root, ec) != root || ec) return;
        fs::recursive_directory_iterator it(root, ec), end;
        for (; !ec && it != end; it.increment(ec)) {
            const auto &path = it->path();
            if (live.contains(path) || path.extension() != ".bin" || it->is_symlink(ec) || !it->is_regular_file(ec)) continue;
            if (owns(path)) fs::remove(path, ec);
        }
    }
};
} // namespace covac::cache

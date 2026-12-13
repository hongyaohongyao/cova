#include "lexer.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <limits>
#include <memory>
#include <stdexcept>
#include <string_view>
#include <utility>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#else
#include <dlfcn.h>
#endif

namespace covac {
namespace {
using std::string;
using std::string_view;
using std::vector;

[[noreturn]] void error(const string& file, int line, const char* reason) {
    throw std::runtime_error(file + ":" + std::to_string(line) + ": " + reason);
}

bool id_start(unsigned char c) { return c >= 128 || c == '_' || std::isalpha(c); }
bool id_part(unsigned char c) { return id_start(c) || std::isdigit(c); }

// Return the byte after the closing quote or zero for a non-literal. Also
// validate malformed tokens that libclang returns as plain punctuation.
std::size_t literal_length(string_view s, const string& file, int line) {
    if (s.empty()) return 0;
    std::size_t i = s.starts_with("u8") ? 2 : (s[0] == 'u' || s[0] == 'U' || s[0] == 'L');
    if (s.substr(i).starts_with("R\"")) {
        i += 2;
        auto open = s.find('(', i);
        if (open == s.npos || open - i > 16 ||
            s.substr(i, open - i).find_first_of(" \\)\r\n\t\f\v") != s.npos)
            error(file, line, "invalid raw string delimiter");
        auto close = ")" + string(s.substr(i, open - i)) + "\"";
        auto end = s.find(close, open + 1);
        if (end == s.npos) error(file, line, "unterminated raw string literal");
        return end + close.size();
    }
    if (i == s.size() || (s[i] != '"' && s[i] != '\'')) return 0;
    const char quote = s[i++];
    while (i < s.size()) {
        char c = s[i++];
        if (c == quote) return i;
        if (c == '\n' || c == '\r') break;
        if (c == '\\' && i < s.size()) {
            if (s.substr(i).starts_with("\r\n")) ++i;
            ++i;
        }
    }
    error(file, line, "unterminated string or character literal");
}

std::size_t number_length(string_view s) {
    std::size_t i = 1;
    while (i < s.size()) {
        const char c = s[i];
        if (id_part(c) || c == '.' || c == '\'') {
            ++i;
            continue;
        }
        if ((c == '+' || c == '-') && string_view("eEpP").find(s[i - 1]) != s.npos) {
            ++i;
            continue;
        }
        break;
    }
    return i;
}

std::size_t operator_length(string_view s) {
    static constexpr string_view ops[] = {">>=", "<<=", "<=>", "...", "->*", "->", "::", ".*", "++",
                                          "--",  "==",  "!=",  "<=",  ">=",  "<<", ">>", "&&", "||",
                                          "+=",  "-=",  "*=",  "/=",  "%=",  "^=", "&=", "|=", "##"};
    for (auto op : ops)
        if (s.starts_with(op)) return op.size();
    return 1;
}

vector<Token> builtin(const string& source, const string& file) {
    vector<Token> result;
    string_view s(source);
    if (s.starts_with("\xef\xbb\xbf")) s.remove_prefix(3);
    int line = 1;
    while (!s.empty()) {
        std::size_t n = 1;
        bool keep = true;
        if (std::isspace(static_cast<unsigned char>(s.front()))) {
            keep = false;
        } else if (s.starts_with("//")) {
            n = 2;
            while (n < s.size()) {
                if (s[n] == '\n') {
                    auto prev = n;
                    if (prev > 0 && s[prev - 1] == '\r') --prev;
                    if (prev == 0 || s[prev - 1] != '\\') break;
                }
                ++n;
            }
            keep = false;
        } else if (s.starts_with("/*")) {
            auto end = s.find("*/", 2);
            if (end == s.npos) error(file, line, "unterminated block comment");
            n = end + 2;
            keep = false;
        } else if (auto length = literal_length(s, file, line)) {
            n = length;
            if (n < s.size() && s[n] == '_')
                while (n < s.size() && id_part(s[n])) ++n;
        } else if (id_start(s.front())) {
            while (n < s.size() && id_part(s[n])) ++n;
        } else if (std::isdigit(static_cast<unsigned char>(s.front())) ||
                   (s.size() > 1 && s.front() == '.' &&
                    std::isdigit(static_cast<unsigned char>(s[1])))) {
            n = number_length(s);
        } else {
            n = operator_length(s);
        }
        if (keep) {
            auto pos = source.size() - s.size();
            result.push_back({source.substr(pos, n), pos, pos + n, line});
        }
        line += static_cast<int>(std::count(s.begin(), s.begin() + n, '\n'));
        s.remove_prefix(n);
    }
    return result;
}

// Stable libclang C ABI subset. Dynamic lookup also lets covac run on hosts
// without LLVM headers or runtime. A tiny virtual TU is used only to obtain
// source locations and raw tokens; it never sees the project's include paths.
struct CXTranslationUnitImpl;
using TU = CXTranslationUnitImpl*;
using Handle = void*;
struct Buffer {
    const char* filename;
    const char* data;
    unsigned long length;
};
struct Location {
    const void* ptr[2];
    unsigned data;
};
struct Range {
    const void* ptr[2];
    unsigned begin, end;
};
struct ClangToken {
    unsigned data[4];
    void* ptr;
};
enum Kind { punctuation, keyword, identifier, literal, comment };

#ifdef _WIN32
using Library = HMODULE;
Library load_library(const char* path) { return LoadLibraryA(path); }
auto symbol(Library lib, const char* name) { return GetProcAddress(lib, name); }
#else
using Library = void*;
Library load_library(const char* path) { return dlopen(path, RTLD_NOW | RTLD_LOCAL); }
auto symbol(Library lib, const char* name) { return dlsym(lib, name); }
#endif

Library find_libclang() {
    if (auto path = std::getenv("COVA_LIBCLANG"); path && *path) {
        if (auto lib = load_library(path)) return lib;
        throw std::runtime_error("cannot load COVA_LIBCLANG=" + string(path));
    }
#ifdef _WIN32
    return load_library("libclang.dll");
#elif defined(__APPLE__)
    return load_library("libclang.dylib");
#else
    if (auto lib = load_library("libclang.so")) return lib;
    for (int version = 24; version >= 12; --version) {
        auto stem = "libclang-" + std::to_string(version) + ".so";
        for (auto suffix : {".1", ""})
            if (auto lib = load_library((stem + suffix).c_str())) return lib;
    }
    return nullptr;
#endif
}

struct Clang {
    Library library{};
    template <typename T> T function(const char* name) const {
        if (!library) return nullptr;
        auto p = symbol(library, name);
        if (!p) throw std::runtime_error("missing libclang symbol: " + string(name));
        return reinterpret_cast<T>(p);
    }

    // Keep the handle loaded for the process lifetime (LLVM uses thread locals).
    Clang() : library(select()) {}
    static Library select() {
        const char* value = std::getenv("COVA_LEXER");
        string mode = value ? value : "";
        if (mode == "builtin") return nullptr;
        if (!mode.empty() && mode != "clang" && mode != "auto")
            throw std::runtime_error("COVA_LEXER must be auto, builtin or clang");
        auto lib = find_libclang();
        if (!lib && mode == "clang")
            throw std::runtime_error("libclang not found; set COVA_LIBCLANG to the shared library path");
        return lib;
    }

#define COVA_CLANG_API(result, name, ...)                                                               \
    result (*name)(__VA_ARGS__) = function<decltype(name)>("clang_" #name)
    COVA_CLANG_API(Handle, createIndex, int, int);
    COVA_CLANG_API(void, disposeIndex, Handle);
    COVA_CLANG_API(TU, parseTranslationUnit, Handle, const char*, const char* const*, int, Buffer*,
                   unsigned, unsigned);
    COVA_CLANG_API(void, disposeTranslationUnit, TU);
    COVA_CLANG_API(Handle, getFile, TU, const char*);
    COVA_CLANG_API(Location, getLocationForOffset, TU, Handle, unsigned);
    COVA_CLANG_API(Range, getRange, Location, Location);
    COVA_CLANG_API(void, tokenize, TU, Range, ClangToken**, unsigned*);
    COVA_CLANG_API(Kind, getTokenKind, ClangToken);
    COVA_CLANG_API(Range, getTokenExtent, TU, ClangToken);
    COVA_CLANG_API(Location, getRangeStart, Range);
    COVA_CLANG_API(Location, getRangeEnd, Range);
    COVA_CLANG_API(void, getSpellingLocation, Location, Handle*, unsigned*, unsigned*, unsigned*);
    COVA_CLANG_API(void, disposeTokens, TU, ClangToken*, unsigned);
#undef COVA_CLANG_API

    vector<Token> tokenize_source(const string& source, const string& file) const {
        if (source.empty()) return {};
        if (source.size() > std::numeric_limits<unsigned>::max() / 2 - 64)
            error(file, 1, "source exceeds libclang offset capacity");
        // Inactive preprocessing keeps Cova syntax out of C++ parsing. Mask #
        // to prevent user directives from terminating the inactive block.
        // Token spellings always come from the original byte ranges.
        constexpr string_view prefix = "#if 0\n";
        auto buffer = string(prefix) + source;
        if (source.starts_with("\xef\xbb\xbf")) buffer.replace(prefix.size(), 3, "   ");
        std::replace(buffer.begin() + prefix.size(), buffer.end(), '#', '\x01');
        buffer += "\n#endif\n";
        Buffer input{"cova-lex.cpp", buffer.data(), static_cast<unsigned long>(buffer.size())};
        const char* args[] = {"-xc++", "-std=c++20", "-nostdinc", "-fno-digraphs", "-fno-trigraphs"};
        std::unique_ptr<void, decltype(disposeIndex)> index(createIndex(0, 0), disposeIndex);
        if (!index) error(file, 1, "libclang index creation failed");
        std::unique_ptr<CXTranslationUnitImpl, decltype(disposeTranslationUnit)> unit(
            parseTranslationUnit(index.get(), input.filename, args, 5, &input, 1, 0),
            disposeTranslationUnit);
        if (!unit) error(file, 1, "libclang translation unit creation failed");
        auto tu = unit.get();
        auto input_file = getFile(tu, input.filename);
        if (!input_file) error(file, 1, "libclang lost the virtual source");
        auto a = getLocationForOffset(tu, input_file, static_cast<unsigned>(prefix.size()));
        auto b =
            getLocationForOffset(tu, input_file, static_cast<unsigned>(prefix.size() + source.size()));
        ClangToken* data = nullptr;
        unsigned count = 0;
        tokenize(tu, getRange(a, b), &data, &count);
        auto cleanup = [&](ClangToken* p) { disposeTokens(tu, p, count); };
        std::unique_ptr<ClangToken, decltype(cleanup)> tokens(data, cleanup);
        vector<Token> result;
        result.reserve(count);
        std::size_t last = 0;
        auto check_gap = [&](std::size_t end) {
            // An unclosed block comment is silently dropped by clang_tokenize.
            auto gap = string_view(source).substr(last, end - last);
            if (auto pos = gap.find("/*"); pos != gap.npos)
                error(
                    file,
                    1 + static_cast<int>(std::count(source.begin(), source.begin() + last + pos, '\n')),
                    "unterminated block comment");
        };
        for (unsigned i = 0; i < count; ++i) {
            auto extent = getTokenExtent(tu, data[i]);
            unsigned begin = 0, end = 0, line = 0;
            getSpellingLocation(getRangeStart(extent), nullptr, &line, nullptr, &begin);
            getSpellingLocation(getRangeEnd(extent), nullptr, nullptr, nullptr, &end);
            if (begin < prefix.size() || end < begin || line < 2)
                error(file, 1, "invalid libclang token location");
            begin -= prefix.size();
            end -= prefix.size();
            if (begin >= source.size()) break;
            check_gap(begin);
            if (end > source.size()) {
                literal_length(string_view(source).substr(begin), file, static_cast<int>(line - 1));
                error(file, static_cast<int>(line - 1), "unterminated literal");
            }
            last = end;
            auto kind = getTokenKind(data[i]);
            if (kind == comment) continue;
            auto spelling = source.substr(begin, end - begin);
            if (kind == punctuation) literal_length(spelling, file, static_cast<int>(line - 1));
            if (spelling == "#" && !result.empty() && result.back().text == "#" &&
                result.back().end == begin) {
                result.back().text = "##";
                result.back().end = end;
            } else {
                result.push_back({std::move(spelling), begin, end, static_cast<int>(line - 1)});
            }
        }
        check_gap(source.size());
        return result;
    }
};

const Clang& backend() {
    static const Clang api;
    return api;
}
} // namespace

std::string lexer_backend() { return backend().library ? "libclang" : "builtin"; }

std::vector<Token> lex(const std::string& source, const std::string& filename) {
    if (source.find('\0') != source.npos) error(filename, 1, "embedded NUL in source");
    if (backend().library) return backend().tokenize_source(source, filename);
    return builtin(source, filename);
}
} // namespace covac

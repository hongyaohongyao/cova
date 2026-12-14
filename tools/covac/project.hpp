#pragma once
#include "runner.hpp"
#include <cstddef>
#include <map>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

namespace covac {
namespace fs = std::filesystem;
using std::string;
using std::vector;
using Strings = vector<string>;

inline string qualify(const string& ns, const string& name) {
    return ns.empty() ? name : ns + "::" + name;
}
// Use ordinary namespace blocks for both host programs and business code.
// Even C++11 source may arrive here with a multi-part namespace after parsing.
inline string namespace_block(const string& ns, const string& body) {
    if (ns.empty()) return body + "\n";
    string out;
    size_t depth = 0;
    for (size_t start = 0; start < ns.size();) {
        const auto next = ns.find("::", start);
        out += "namespace " + ns.substr(start, next - start) + " {\n";
        ++depth;
        if (next == string::npos) break;
        start = next + 2;
    }
    return out + body + "\n" + string(depth, '}') + "\n";
}
inline bool record(const string& k) { return k == "class" || k == "struct"; }
[[noreturn]] inline void error(const string& at, const string& msg) {
    throw std::runtime_error(at + ": " + msg);
}

struct Options {
    fs::path root, out, sdk;
    vector<fs::path> includes, annotation_includes;
    string host = "c++", host_std = "14";
    bool fixed_cpp_outputs = false;
    bool allow_annotations = false, processor_bundles = false, named_bundle = false;
    fs::path processor_root;
    vector<fs::path> processors;
};
struct Attribute {
    string name, args, origin;
};
struct TypeSpec {
    // The first cv pair belongs to the named object. Each top-level '*'
    // starts a separate pair, in the same order as the source tokens.
    struct Cv { bool is_const = false, is_volatile = false; };
    Cv object;
    vector<Cv> pointers;
    enum class Ref { none, lvalue, rvalue } reference = Ref::none;
    Strings array_dimensions;
    bool is_partial = false;
    string spelling, name;
    string id;        // Simple lookup key, empty for complex type expressions.
    string qualified; // Canonical Cova declaration name, when resolved.
};
struct BaseSpec : TypeSpec {
    string access;
    bool is_virtual = false;
};
struct ParameterSpec {
    string name, default_value;
    TypeSpec type;
};
struct Decl {
    string ns, name, kind, access, initializer;
    TypeSpec type; // Field type or callable result, empty for constructors and destructors.
    vector<ParameterSpec> parameters;
    bool is_static = false, is_virtual = false, is_const = false;
    bool is_override = false, is_final = false, is_constructor = false, is_destructor = false;
    bool is_mutable = false, is_constexpr = false, is_inline = false, is_thread_local = false;
    bool is_explicit = false, is_consteval = false, is_noexcept = false, is_volatile = false;
    bool is_pure_virtual = false, is_deleted = false, is_defaulted = false;
    bool is_lvalue_qualified = false, is_rvalue_qualified = false;
    string noexcept_expression, explicit_expression, bit_width;
    string alias_target;
    // The SDK sees the original declaration and signature before output is split.
    struct Definition {
        enum class Kind { none, callable, global, internal, constant } kind = Kind::none;
        string scope, result, declarator, initializer, body;
        size_t nested_type = string::npos;
        bool trailing = false;
    } definition;
    bool has_default_argument = false;
    string header, impl; // For records header is the text preceding the opening brace.
    string file;
    size_t source_file_id = 0;
    size_t source_begin = 0;
    size_t source_end = 0;
    int line = 1;
    size_t unit = 0;
    struct Reference {
        string id, qualified;
        bool implementation, body, pointer, template_argument, smart_pointer, call, scope;
    };
    vector<Reference> uses;
    vector<Attribute> attrs;
    vector<BaseSpec> bases;
    size_t source_id = 0; // Local to the processor snapshot, including individual overloads.
    size_t body_offset = string::npos; // Opening brace in impl, or header for inline functions.
    struct {
        Strings before, after, start, end;
    } inserts;
    vector<Decl> members;
    string key() const { return qualify(ns, name); }
    string origin() const { return file + ":" + std::to_string(line); }
};
struct Import {
    string ns, code, target;
    bool wildcard;
    size_t before = string::npos; // Next declaration in the original unit.
};
struct Unit {
    string rel; // Relative source path without .cova
    Strings includes;
    vector<Import> imports;
    vector<Import> private_imports;
    Strings implementation_preamble;
    bool ordered = false;
};
struct HostRegistry {
    string source; // Common C++ definitions shared by the host programs.
    struct Entry {
        string key, origin;
        string label() const { return origin + " [processor " + key + "]"; }
    };
    vector<Entry> processors;
};
inline constexpr const char* named_entry = "processor-units.cxx";
enum class Input { business, host, generated };
struct Project {
    HostRegistry registry;
    vector<Unit> units;
    vector<Decl> decls;
    vector<string> sources; // Original and generated Cova input buffers.
    std::map<string, Strings> bundles; // CMake entry -> virtual unit stems
    std::map<string, size_t> named; // Cova-managed types only
    std::set<string> namespaces;
    void index_types(size_t first, Input input);
    string import_target(const Import& u) const;
    string lookup_symbol(const string& id, const Decl& scope,
                         const std::map<string, size_t>& symbols) const;
    string lookup_type(const string& id, const Decl& scope) const {
        return lookup_symbol(id, scope, named);
    }
    void resolve_types();
};
inline string parent_scope(const string& ns) {
    const auto pos = ns.rfind("::");
    return pos == string::npos ? "" : ns.substr(0, pos);
}
string read_file(const fs::path&);
void parse_source(Project&, size_t, const string&, const string&, Input, string ns = {}, const string& owner = "");
void annotate(Project&, const Project& host, const Options&);
void split_definitions(Project&);
void generate(const Project&, const Options&);
} // namespace covac

#pragma once
#include "runner.hpp"
#include <algorithm>
#include <cstddef>
#include <map>
#include <memory>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

namespace covac {
namespace fs = std::filesystem;
using std::string;
using std::vector;
using Strings = vector<string>;

struct Name {
    Strings parts;
    bool global = false;
    bool operator==(const Name &) const = default;
    bool empty() const { return parts.empty(); }
    bool single() const { return !global && parts.size() == 1; }
    const string &leaf() const { return parts.back(); }
    Name parent() const {
        auto n = *this;
        if (!n.empty())
            n.parts.pop_back();
        return n;
    }
    Name child(const string &id) const {
        auto n = *this;
        n.parts.push_back(id);
        return n;
    }
    Name append(const Name &tail) const {
        if (tail.global)
            return tail;
        auto n = *this;
        n.parts.insert(n.parts.end(), tail.parts.begin(), tail.parts.end());
        return n;
    }
    bool encloses(const Name &other) const {
        return parts.size() <= other.parts.size() &&
               std::equal(parts.begin(), parts.end(), other.parts.begin());
    }
    string key(const string &sep = "::") const {
        string out;
        for (const auto &id : parts) {
            if (!out.empty())
                out += sep;
            out += id;
        }
        return out;
    }
};
inline string namespace_block(const Name &ns, const string &body) {
    if (ns.empty())
        return body + "\n";
    string out;
    for (auto &segment : ns.parts)
        out += "namespace " + segment + " {\n";
    return out + body + "\n" + string(ns.parts.size(), '}') + "\n";
}
enum class Kind {
    Raw,
    Class,
    Struct,
    Enum,
    Alias,
    TemplateType,
    Template,
    Method,
    Function,
    Variable,
    Field,
    Padding,
    Forward,
    Local,
    Nested,
    Directive,
    Using,
    Friend,
    Macro,
    Skip
};
inline bool record(Kind k) {
    return k == Kind::Class || k == Kind::Struct;
}
inline bool type_symbol(Kind k) {
    return record(k) || k == Kind::Alias || k == Kind::Enum || k == Kind::TemplateType;
}
inline const string &spelling(Kind k) {
    static const string names[] = {"raw",           "class",    "struct",  "enum",     "alias",
                                   "template_type", "template", "method",  "function", "variable",
                                   "field",         "padding",  "forward", "local",    "nested_definition",
                                   "directive",     "using",    "friend",  "macro",    "skip"};
    return names[static_cast<size_t>(k)];
}
[[noreturn]] inline void error(const string &at, const string &msg) {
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
    struct Cv {
        bool is_const = false, is_volatile = false;
    };
    Cv object;
    vector<Cv> pointers;
    enum class Ref { none, lvalue, rvalue } reference = Ref::none;
    Strings array_dimensions;
    bool is_partial = false;
    string spelling, name;
    Name id;          // CST name segments. Complex type expressions have no direct lookup key.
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
struct Subject {
    Name ns;
    Kind kind = Kind::Raw;
    string name, access, initializer;
    TypeSpec type; // Field type or callable result, empty for constructors and destructors.
    vector<ParameterSpec> parameters;
    bool is_static = false, is_virtual = false, is_const = false;
    bool is_override = false, is_final = false, is_constructor = false, is_destructor = false;
    bool is_mutable = false, is_constexpr = false, is_inline = false, is_thread_local = false;
    bool is_explicit = false, is_consteval = false, is_noexcept = false, is_volatile = false;
    bool is_pure_virtual = false, is_deleted = false, is_defaulted = false;
    bool is_lvalue_qualified = false, is_rvalue_qualified = false;
    string noexcept_expression, explicit_expression, bit_width;
    Name alias_target;
    // The SDK sees the original declaration and signature before output is split.
    struct Definition {
        enum class Kind { none, callable, global, internal, constant } kind = Kind::none;
        string scope, result, declarator, initializer, body;
        size_t nested_type = string::npos;
        bool trailing = false;
    } definition;
    bool has_default_argument = false;
    bool replay_directive = false;
    string header, impl; // For records header is the text preceding the opening brace.
    string file;
    size_t source_file_id = 0;
    size_t source_begin = 0;
    size_t source_end = 0;
    int line = 1;
    size_t unit = 0;
    struct Reference {
        Name qualified;
        bool implementation, body, pointer, template_argument, smart_pointer, call, scope;
    };
    vector<Reference> uses;
    vector<Attribute> attrs;
    vector<BaseSpec> bases;
    size_t source_id = 0;              // Local to the processor snapshot, including individual overloads.
    size_t body_offset = string::npos; // Opening brace in impl, or header for inline functions.
    struct {
        Strings before, after, start, end;
    } inserts;
    vector<Subject> members;
    string key() const { return ns.child(name).key(); }
    string origin() const { return file + ":" + std::to_string(line); }
};
using Decl = Subject;
struct Import {
    Name ns;
    string code;
    Name target;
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
inline constexpr const char *named_entry = "processor-units.cxx";
enum class Input { business, host, generated };
namespace cst { class Context; }
struct Project {
    bool deferred = false;
    vector<std::shared_ptr<cst::Context>> trees;
    HostRegistry registry;
    vector<Unit> units;
    vector<Decl> decls;
    vector<string> syntax_snapshots;
    vector<string> sources;            // Original and generated Cova input buffers.
    std::map<string, Strings> bundles; // CMake entry -> virtual unit stems
    std::map<string, size_t> named;    // Cova-managed types only
    std::set<string> namespaces;
    void index_types(size_t first, Input input);
    Name import_target(const Import &u) const;
    string lookup_symbol(const Name &id, const Decl &scope, const std::map<string, size_t> &symbols) const;
    string lookup_type(const Name &id, const Decl &scope) const { return lookup_symbol(id, scope, named); }
    void resolve_types();
};
string read_file(const fs::path &);
void parse_source(Project &, size_t, const string &, const string &, Input, Name ns = {},
                  const string &owner = "");
void finish_syntax(Project &, vector<vector<Patch>> &);
void annotate(Project &, const Project &host, const Options &);
void split_definitions(Project &);

} // namespace covac

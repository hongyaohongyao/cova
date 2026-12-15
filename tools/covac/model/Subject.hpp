#pragma once
#include "model/Type.hpp"

namespace covac {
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
    Skip,
    Block,
    AnonymousBlock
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
                                   "directive",     "using",    "friend",  "macro",    "skip", "block", "anonymous_block"};
    return names[static_cast<size_t>(k)];
}
[[noreturn]] inline void error(const string &at, const string &msg) {
    throw std::runtime_error(at + ": " + msg);
}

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
    // Declaration indexes remain stable while the two projections share block ancestry.
    std::shared_ptr<const Subject> parent_block;
    struct Wrap {
        Strings before, after;
        bool joins_next = false;
    } wrap;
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
} // namespace covac

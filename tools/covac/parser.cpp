#include "project.hpp"
#include "lexer.hpp"
#include <algorithm>
#include <cctype>
#include <limits>

namespace covac {
namespace {
using Index = size_t;
constexpr auto none = std::numeric_limits<Index>::max();
bool one(const string& x, std::initializer_list<const char*> values) {
    return std::any_of(values.begin(), values.end(), [&](auto v) { return x == v; });
}
bool identifier(const string& s) {
    if (s.empty()) return false;
    const unsigned char c = s.front();
    return std::isalpha(c) || c == '_' || c >= 128;
}
string trim(string s) {
    auto b = s.find_first_not_of(" \r\t\n");
    return b == string::npos ? "" : s.substr(b, s.find_last_not_of(" \r\t\n") - b + 1);
}

// Parse declaration boundaries. Function bodies are byte slices. Paired delimiters
// let us skip a whole expression without interpreting overloads or template syntax.
class Parser {
    Project& p;
    Input input;
    size_t uid;
    const string& src;
    size_t source_file_id;
    string file;
    vector<Token> t;
    vector<Index> end;
    Index count;
    vector<const Decl*> classes;
    Index directive_end(Index start, const string& block) const {
        Index i = start + 1;
        int nested = 0;
        const string close = block == "(" ? ")" : "}";
        while (i < count && (t[i].line == t[i - 1].line || at(i - 1) == "\\")) {
            if (!block.empty()) {
                if (at(i) == close && !nested) break;
                if (at(i) == block) ++nested;
                if (at(i) == close) --nested;
            }
            ++i;
        }
        return i;
    }

    string class_path() const {
        string path;
        for (auto* c : classes) path = qualify(path, c->name);
        return path;
    }

    // Before the qualified function name, C++ looks up return types in
    // namespace scope. Parameters and trailing return types already see the class.
    string return_scope(const string& id) const {
        string path, matched;
        for (auto c : classes) {
            path = qualify(path, c->name);
            for (const auto& m : c->members)
                if ((record(m.kind) || m.kind == "alias" || m.kind == "enum" || m.kind == "forward") && m.name == id)
                    matched = path;
        }
        return matched.empty() ? string{} : matched + "::";
    }
    const string& at(Index i) const {
        static const string empty;
        return i < count ? t[i].text : empty;
    }
    string loc(Index i) const {
        return file + ":" + std::to_string(i < count ? t[i].line : count ? t.back().line : 1);
    }
    [[noreturn]] void fail(Index i, const string& m) const { error(loc(i), m); }
    string slice(Index a, Index b) const {
        if (a >= b || b > count) return {};
        return src.substr(t[a].begin, t[b - 1].end - t[a].begin);
    }
    std::set<string> undefined_macros;
    void match() {
        vector<Index> stack, conditionals;
        for (Index i = 0; i < count; ++i) {
            const auto& s = at(i);
            if (s == "#") {
                if (at(i + 1) == "undef") undefined_macros.insert(at(i + 2));
                if (one(at(i+1), {"if", "ifdef", "ifndef"})) conditionals.push_back(i);
                if (one(at(i+1), {"else", "elif", "endif"})) {
                    if (conditionals.empty()) fail(i, "unmatched preprocessor directive");
                    if (at(i+1) == "endif") conditionals.pop_back();
                }
                const bool macro_block = !stack.empty() && stack.back() >= 2 &&
                    at(stack.back() - 2) == "@" &&
                    at(stack.back() - 1) == "private_scope";
                end[i] = directive_end(i, macro_block ? at(stack.back()) : "");
                i = end[i] - 1;
                continue;
            }
            if (one(s, {"(", "[", "{"})) stack.push_back(i);
            if (one(s, {")", "]", "}"})) {
                if (stack.empty()) fail(i, "unexpected '" + s + "'");
                Index first = stack.back();
                stack.pop_back();
                if ((s == ")" && at(first) != "(") || (s == "]" && at(first) != "[") ||
                    (s == "}" && at(first) != "{"))
                    fail(i, "mismatched delimiter opened at " + loc(first));
                end[first] = i + 1;
            }
        }
        if (!conditionals.empty()) fail(conditionals.back(), "unterminated #if");
        if (!stack.empty()) fail(stack.back(), "unclosed delimiter");
    }
    string qualified_name(Index& i) const {
        bool absolute = at(i) == "::";
        if (absolute) ++i;
        if (!identifier(at(i))) fail(i, "expected a name");
        string name = at(i++);
        while (at(i) == "::") {
            if (!identifier(at(i + 1))) fail(i, "expected a qualified name");
            name += "::" + at(i + 1);
            i += 2;
        }
        return absolute ? "::" + name : name;
    }
    static bool specifier(const string& word) {
        return one(word, {"static", "virtual", "explicit", "inline", "friend", "constexpr", "consteval",
                          "constinit", "extern", "register", "mutable", "thread_local"});
    }
    static bool builtin(const string& word) {
        return one(word, {"void", "bool", "char", "char8_t", "char16_t", "char32_t", "wchar_t", "float",
                          "double", "signed", "unsigned", "short", "int", "long", "auto"});
    }

    // Keep the original expression. Only a single qualified identifier,
    // optionally decorated with cv, pointers or references, needs looking up.
    TypeSpec type_spec(Index first, Index last, Decl* decl = nullptr) const {
        TypeSpec result;
        bool simple = true;
        int angles = 0;
        Index part = first;
        auto append = [&](Index stop) {
            if (part >= stop) return;
            if (!result.spelling.empty()) result.spelling += ' ';
            result.spelling += slice(part, stop);
        };
        for (Index i = first; i < last; i = end[i]) {
            const auto& word = at(i);
            // Qualifiers inside template arguments belong to those arguments.
            // end[] already skips paired (), [] and {} including decltype bodies.
            if (word == "<") {
                simple = false;
                ++angles;
                continue;
            }
            if (angles) {
                if (word == ">" || word == ">>")
                    angles = std::max(0, angles - (word == ">>" ? 2 : 1));
                continue;
            }
            if (specifier(word) || (word == "[" && at(i + 1) == "[") || word == "alignas") {
                if (decl) {
                    if (word == "static") decl->is_static = true;
                    if (word == "virtual") decl->is_virtual = true;
                    if (word == "mutable") decl->is_mutable = true;
                    if (word == "constexpr") decl->is_constexpr = true;
                    if (word == "consteval") decl->is_consteval = true;
                    if (word == "inline") decl->is_inline = true;
                    if (word == "thread_local") decl->is_thread_local = true;
                    if (word == "explicit") {
                        decl->is_explicit = true;
                        if (i + 1 < last && at(i + 1) == "(")
                            decl->explicit_expression = slice(i + 2, end[i + 1] - 1);
                    }
                }
                append(i);
                if ((word == "alignas" || word == "explicit") && at(i + 1) == "(") ++i;
                if (word == "extern" && at(i + 1).starts_with('"')) ++i;
                part = end[i];
                continue;
            }
            if (word == "const" || word == "volatile") {
                auto& cv = result.pointers.empty() ? result.object : result.pointers.back();
                if (word == "const") cv.is_const = true;
                else cv.is_volatile = true;
                continue;
            }
            if (word == "*") {
                result.pointers.emplace_back();
                continue;
            }
            if (word == "&" || word == "&&") {
                result.reference = word == "&" ? TypeSpec::Ref::lvalue : TypeSpec::Ref::rvalue;
                continue;
            }
            if (one(word, {"struct", "class", "typename"})) continue;
            if (builtin(word)) {
                if (!result.name.empty()) result.name += ' ';
                result.name += word;
                simple = false;
            } else if (word == "::") {
                if (i + 1 < last && at(i + 1) == "*") {
                    // A pointer to a member does not point to its owning class.
                    result.is_partial = true;
                    simple = false;
                }
                result.id += word;
            } else if (identifier(word)) {
                if (!result.id.empty() && !result.id.ends_with("::")) simple = false;
                result.name = word;
                result.id += word;
            } else {
                // Skip opaque expressions but keep scanning for outer qualifiers.
                simple = false;
            }
        }
        append(last);
        if (!simple) result.id.clear();
        if (result.is_partial) result.name.clear();
        return result;
    }

    // Only commas outside balanced expressions and template arguments split
    // the list. Use the very same boundaries to strip defaults in .cpp files.
    Index comma(Index first, Index limit) const {
        int angles = 0;
        Index pending = limit;
        for (Index i = first; i < limit; i = end[i]) {
            if (at(i) == ",") {
                if (!angles) return i;
                if (pending == limit) pending = i;
            }
            // A '<' in a default can be a comparison. Keep the first
            // candidate comma until we actually see the closing '>'.
            if (at(i) == "=" && pending != limit) return pending;
            if (at(i) == "<") ++angles;
            if (at(i) == ">" && angles) --angles;
            if (at(i) == ">>") angles = std::max(0, angles - 2);
            if (!angles) pending = limit;
        }
        return pending;
    }

    // Only a run of brackets at the end of a declarator describes its array
    // bounds. Subscripts in a template argument or decltype are not extents.
    Index array_suffix(Index first, Index last, Strings& dimensions) const {
        Index suffix = last;
        for (Index i = first; i < last; i = end[i]) {
            if (at(i) != "[" || at(i + 1) == "[") suffix = last;
            else if (suffix == last) suffix = i;
        }
        for (Index i = suffix; i < last; i = end[i])
            dimensions.push_back(slice(i + 1, end[i] - 1));
        return suffix;
    }

    // (*name), (&name) and (ns::Class::*name) introduce an object, not
    // the argument list of a method. Leave nested signatures as source text.
    bool indirection_group(Index open) const {
        Index j = open + 1;
        if (at(j) == "::") ++j;
        while (identifier(at(j)) && at(j + 1) == "::") j += 2;
        return one(at(j), {"*", "&", "&&"});
    }

    // Shared by fields, parameters and typedef. An unnamed parameter returns
    // none. Always preserve the written type with only the identifier removed.
    Index data_type(TypeSpec& type, Index first, Index last, Decl* decl = nullptr,
                    bool abstract = false) const {
        if (first >= last) fail(first, "expected a type");
        Strings dimensions;
        const Index suffix = array_suffix(first, last, dimensions);
        if (suffix == first) fail(first, "expected an element type");
        int angles = 0;
        for (Index i = first; i < suffix; i = end[i]) {
            const auto& word = at(i);
            if (word == "<") ++angles;
            if (word == ">" || word == ">>") angles = std::max(0, angles - (word == ">>" ? 2 : 1));
            if (angles || word != "(" || i == first ||
                one(at(i - 1), {"decltype", "alignas", "sizeof", "__attribute__"})) continue;
            if (!indirection_group(i))
                fail(i, "unsupported nested declarator; use a named type alias");
            const Index close = end[i] - 1;
            Strings inner;
            const auto bound = array_suffix(i + 1, close, inner);
            Index name = none;
            if (!abstract && identifier(at(bound - 1)) && !one(at(bound - 1), {"const", "volatile"}))
                name = bound - 1;
            const auto split = name == none ? bound : name;
            for (Index k = i + 1; k < split; k = end[k])
                if (at(k) == "(") fail(k, "nested declarator requires a named type alias");
            type = type_spec(first, i, decl);
            auto ptr = type_spec(i + 1, split);
            const bool function = end[i] < suffix && at(end[i]) == "(";
            if (function || ptr.is_partial) {
                // A callback's result and a member pointer's owner are not
                // the type of the field itself. Do not expose false links.
                type.id.clear();
                type.name.clear();
                if (function) {
                    type.object = {};
                    type.pointers.clear();
                    type.reference = TypeSpec::Ref::none;
                }
            }
            type.is_partial = true;
            type.pointers.insert(type.pointers.end(), ptr.pointers.begin(), ptr.pointers.end());
            if (ptr.reference != TypeSpec::Ref::none) type.reference = ptr.reference;
            type.array_dimensions = std::move(inner);
            type.array_dimensions.insert(type.array_dimensions.end(), dimensions.begin(), dimensions.end());
            type.spelling += src.substr(t[i - 1].end, t[i].begin - t[i - 1].end);
            type.spelling += name == none ? slice(i, last) : slice(i, name) + slice(name + 1, last);
            return name;
        }
        Index name = suffix - 1;
        if (abstract || name == first || !identifier(at(name)) || at(name - 1) == "::" ||
            builtin(at(name)) || one(at(name), {"const", "volatile"})) {
            name = none;
        } else {
            type = type_spec(first, name, decl);
            // "const T" can be a parameter with no name at all.
            if (type.name.empty() && !type.is_partial) name = none;
        }
        if (name == none) type = type_spec(first, suffix, decl);
        type.array_dimensions = std::move(dimensions);
        type.spelling += slice(suffix, last);
        return name;
    }

    using Defaults = vector<std::pair<Index, Index>>;
    Defaults parameters(Decl& d, Index paren) const {
        Defaults defaults;
        const Index last = end[paren] - 1;
        if (last == paren + 2 && at(paren + 1) == "void") return defaults;
        for (Index i = paren + 1; i < last;) {
            const Index stop = comma(i, last);
            Index eq = i;
            while (eq < stop && at(eq) != "=") eq = end[eq];
            if (eq == i) fail(i, "expected a parameter");
            ParameterSpec param;
            if (eq < stop) {
                param.default_value = slice(eq + 1, stop);
                defaults.emplace_back(eq, stop);
            }
            const auto name = data_type(param.type, i, eq);
            if (name != none) param.name = at(name);
            d.parameters.push_back(std::move(param));
            i = stop + 1;
        }
        return defaults;
    }

    Defaults callable(Decl& d, Index first, Index name, Index paren, Index limit, const string& owner) const {
        d.is_constructor = !owner.empty() && d.name == owner;
        d.is_destructor = !owner.empty() && at(name) == "~";
        d.type = type_spec(first, name, &d);
        if (d.is_constructor || d.is_destructor) d.type = {};
        if (d.type.spelling.empty() && at(name) == "operator")
            d.type = type_spec(name + 1, paren);
        // The cv/ref qualifiers on a trailing return type belong to that type.
        // Skip each complete exception expression and stop at a requires clause.
        Index trailing = none;
        for (Index i = end[paren]; i < limit; i = end[i]) {
            const auto& word = at(i);
            if (word == "requires" || word == "=") {
                if (word == "=") {
                    d.is_pure_virtual = at(i + 1) == "0";
                    d.is_deleted = at(i + 1) == "delete";
                    d.is_defaulted = at(i + 1) == "default";
                }
                limit = i;
                break;
            }
            if (word == "->") trailing = i + 1;
            if (trailing != none) continue;
            if (word == "const") d.is_const = true;
            if (word == "volatile") d.is_volatile = true;
            if (word == "&") d.is_lvalue_qualified = true;
            if (word == "&&") d.is_rvalue_qualified = true;
            if (word == "noexcept") {
                d.is_noexcept = true;
                if (i + 1 < limit && at(i + 1) == "(")
                    d.noexcept_expression = slice(i + 2, end[i + 1] - 1);
            }
        }
        while (limit > (trailing == none ? end[paren] : trailing + 1) &&
               one(at(limit - 1), {"override", "final"}) && at(limit - 2) != "::") {
            if (at(--limit) == "override") d.is_override = true;
            else d.is_final = true;
        }
        if (trailing != none) data_type(d.type, trailing, limit, nullptr, true);
        if (d.is_override || d.is_final || d.is_pure_virtual) d.is_virtual = true;
        return parameters(d, paren);
    }

    // Read base spellings without resolving types or expanding macros. Nested
    // template arguments and bracketed expressions do not separate bases.
    vector<BaseSpec> base_specs(Index i, Index limit, bool is_struct) const {
        vector<BaseSpec> bases;
        while (i < limit && at(i) != ":") i = end[i];
        if (i == limit) return bases;
        ++i;
        while (i < limit) {
            BaseSpec base;
            base.access = is_struct ? "public" : "private";
            while (i < limit) {
                if (at(i) == "virtual")
                    base.is_virtual = true;
                else if (one(at(i), {"public", "protected", "private"}))
                    base.access = at(i);
                else if (!(at(i) == "[" && at(i + 1) == "["))
                    break;
                i = end[i];
            }
            const Index first = i;
            i = comma(first, limit);
            if (first == i) fail(i, "expected a base type");
            static_cast<TypeSpec&>(base) = type_spec(first, i);
            bases.push_back(std::move(base));
            if (i < limit) ++i;
        }
        return bases;
    }

    // Rewrite only a bare key followed by '=' at the start of an argument.
    // Keep every expression intact. Matched (), {} and [] are skipped.
    string dictionary_args(Index first, Index limit) const {
        if (first == limit) return {};
        string result;
        size_t cursor = t[first].begin;
        std::set<string> keys;
        for (Index j = first; j < limit; j = end[j]) {
            if (j != first && at(j - 1) != ",") continue;
            if (!identifier(at(j)) || at(j + 1) != "=") continue;
            if (!keys.insert(at(j)).second) fail(j, "duplicate annotation key '" + at(j) + "'");
            if (j + 2 >= limit || at(j + 2) == ",") fail(j, "missing value for annotation key '" + at(j) + "'");
            result += src.substr(cursor, t[j].begin - cursor);
            result += "::cova::detail::ArgumentKey{\"" + at(j) + "\"}";
            cursor = t[j].end;
        }
        return result + src.substr(cursor, t[limit - 1].end - cursor);
    }

    vector<Attribute> attributes(Index& i) const {
        vector<Attribute> attrs;
        while (at(i) == "@") {
            Attribute a;
            a.origin = loc(i++);
            a.name = qualified_name(i);
            if (a.name.starts_with("::")) a.name.erase(0, 2);
            if (at(i) == "(") {
                a.args = dictionary_args(i + 1, end[i] - 1);
                i = end[i];
            }
            attrs.push_back(std::move(a));
        }
        return attrs;
    }
    // Preserve template bodies verbatim. A template must be visible at use sites.
    void template_decl(Decl& d, Index& i, Index limit) {
        const Index first = i++;
        if (at(i) != "<") fail(first, "expected template parameter list");
        int depth = 0;
        do {
            if (at(i) == "<") ++depth;
            if (at(i) == ">") --depth;
            if (at(i) == ">>") depth -= 2;
            i = end[i];
        } while (depth > 0 && i < limit);
        if (depth || i == limit) fail(first, "incomplete template");
        d.kind = "template";
        if (record(at(i)) || at(i) == "using") {
            // A specialization shares its primary template's symbol.
            if (record(at(i)) && at(i+2) == "<") {
                d.kind = "template";
                p.units[uid].ordered = true;
            } else if (record(at(i)) && at(i+2) == ";") d.kind = "forward";
            else d.kind = "template_type";
            d.name = at(i+1);
        }
        for (; i < limit; i = end[i]) {
            if (at(i) == "(" && d.name.empty() && identifier(at(i-1))) d.name = at(i-1);
            if (at(i) != ";" && at(i) != "{") continue;
            if (at(i) == "{" && one(at(end[i]), {",", "{"})) continue;
            i = end[i];
            if (i < limit && at(i) == ";") ++i;
            d.header = slice(first, i);
            return;
        }
        fail(first, "incomplete template declaration");
    }
    // Returns a definition prefix. Default arguments, virtual and override
    // belong to the declaration only.
    string definition(Index first, Index name, Index paren, Index body, const string& owner,
                      const Defaults& defaults, const string& ns = {}) const {
        string s;
        size_t cursor = t[first].begin;
        auto skip = [&](Index a, Index b) {
            auto cut = t[a].begin;
            if (at(a) == "=")
                while (cut > cursor && (src[cut - 1] == ' ' || src[cut - 1] == '\t')) --cut;
            s += src.substr(cursor, cut - cursor);
            cursor = t[b - 1].end;
        };
        for (Index i = first; i < name; ++i) {
            if (ns.empty() && !owner.empty() && identifier(at(i)) && at(i - 1) != "::" &&
                !one(at(i - 1), {".", "->"})) {
                auto prefix = return_scope(at(i));
                if (!prefix.empty()) {
                    s += src.substr(cursor, t[i].begin - cursor) + prefix;
                    cursor = t[i].begin;
                }
            }
            if (one(at(i), {"virtual", "static", "explicit"}) && !owner.empty()) {
                Index last = i + 1;
                if (at(i) == "explicit" && at(i + 1) == "(") last = end[i + 1];
                skip(i, last);
                i = last - 1;
            }
        }
        s += src.substr(cursor, t[name].begin - cursor);
        // A trailing result type is looked up after the qualified declarator.
        // This preserves class aliases without guessing the origin of native names.
        string result;
        if (!ns.empty()) {
            result = trim(s);
            if (result != "auto") s = result.empty() ? "" : "auto ";
            else result.clear();
            s += ns + "::";
        }
        if (!owner.empty()) s += class_path() + "::";
        cursor = t[name].begin;
        const Index close = end[paren] - 1;
        for (auto [start, stop] : defaults) skip(start, stop);
        for (Index i = close + 1; i < body && at(i) != ":"; i = end[i])
            if (one(at(i), {"override", "final"})) skip(i, i + 1);
        s += src.substr(cursor, t[body].begin - cursor);
        return trim(s) + (result.empty() ? "" : " -> " + result);
    }

    // Reparse each declarator with just the common specifiers. Do not copy
    // the first pointer, reference, array bound or initializer to its siblings.
    void variables(Decl& group, Index first, Index sep, Index semi, const string& owner) {
        Index prefix = sep;
        for (Index j = first; j < sep; j = end[j]) {
            if (one(at(j), {"=", "{", ":"})) {
                prefix = j;
                break;
            }
            if (at(j) == "(" && indirection_group(j)) {
                prefix = j;
                break;
            }
        }
        if (prefix == sep || at(prefix) != "(") {
            Strings dimensions;
            prefix = array_suffix(first, prefix, dimensions);
            if (prefix <= first + 1 || !identifier(at(prefix - 1)))
                fail(first, "expected a named variable");
            --prefix;
            while (prefix > first) {
                Index op = prefix;
                while (op > first && one(at(op - 1), {"const", "volatile"})) --op;
                if (op == first || !one(at(op - 1), {"*", "&", "&&"})) break;
                prefix = op - 1;
            }
        }
        if (prefix <= first || at(prefix - 1) == "::")
            fail(first, "use a type alias for this declarator");
        const auto common = slice(first, prefix) + " ";
        group.kind = "group";
        for (Index start = prefix; start < semi; start = sep + 1) {
            sep = comma(start, semi);
            if (start == sep || sep + 1 == semi) fail(start, "missing variable after comma");
            string code = common + slice(start, sep) + ";";
            Project scratch;
            Parser child(scratch, 0, code, file, input);
            Index pos = 0;
            Decl item;
            child.ordinary(item, pos, child.count, owner);
            if (pos != child.count || !one(item.kind, {"field", "variable", "local"}))
                fail(start, "declare functions separately");
            item.ns = group.ns;
            item.unit = uid;
            item.file = file;
            item.line = t[start].line;
            item.access = group.access;
            item.attrs = group.attrs;
            item.source_file_id = source_file_id;
            item.source_begin = t[first].begin;
            item.source_end = t[semi].end;
            for (const auto& token : child.t) item.tokens.push_back(token.text);
            if (!item.header_count) item.header_count = item.tokens.size();
            group.members.push_back(std::move(item));
        }
    }

    // Handles ordinary data members, free variables and functions.
    void ordinary(Decl& d, Index& i, Index limit, const string& owner) {
        const Index first = i;
        Index paren = none, init = none, body = none, colon = none;
        bool header_body = false, internal = false, has_auto = false, trailing = false;
        bool grouped = false;
        int angles = 0;
        for (; i < limit && at(i) != ";"; i = end[i]) {
            const auto& token = at(i);
            if (token == "#" || token == "@") fail(i, "unexpected token inside declaration");
            if (at(first) == "typedef" || at(first) == "using") continue;
            if (init != none) continue;
            if (paren == none && colon == none) {
                if (token == "<") ++angles;
                if (token == ">" || token == ">>") angles = std::max(0, angles - (token == ">>" ? 2 : 1));
                if (angles) continue;
            }
            if (token == "friend" && !owner.empty()) header_body = true;
            if (token == "operator") {
                if (owner.empty()) fail(i, "free operator declarations require a native C++ header");
                // Preserve operator names, conversion types and suffixes verbatim.
                // C++ can compile member operators directly in the class definition.
                auto op = i;
                while (i < limit && at(i) != "{" && at(i) != ";") i = end[i];
                if (i >= limit) fail(first, "expected operator definition");
                d.kind = "method";
                // The first () in operator() is part of the operator name.
                Index args = op + 1;
                if (at(args) == "(" && at(end[args]) == "(") args = end[args];
                while (args < i && at(args) != "(") args = end[args];
                if (args == i) fail(op, "expected operator parameters");
                d.name = slice(op, args);
                const auto defaults = callable(d, first, op, args, i, owner);
                if (at(i) == "{" && !header_body && !has_auto && op > first &&
                    at(first) != "explicit" && at(first) != "virtual") {
                    d.header_count = i - first;
                    d.header = slice(first, i) + ";";
                    d.impl = definition(first, op, args, i, owner, defaults, d.ns) + " ";
                    d.body_offset = d.impl.size();
                    d.impl += slice(i, end[i]);
                    i = end[i];
                    return;
                }
                if (at(i) == "{") d.body_offset = t[i].begin - t[first].begin;
                i = end[i];
                d.header = slice(first, i);
                return;
            }
            if (token == "static" && owner.empty()) internal = true;
            if (token == "auto") has_auto = true;
            if (token == "->") trailing = true;
            if (one(token, {"inline", "constexpr", "consteval"})) header_body = true;
            if (token == "=" && paren == none && init == none) init = i;
            if (token == "(" && paren == none && colon == none && !grouped && i > first &&
                !one(at(i - 1),
                     {"alignas", "decltype", "explicit", "noexcept", "sizeof", "__attribute__"})) {
                if (indirection_group(i)) grouped = true;
                else paren = i;
            }
            if (token == ":" && colon == none) colon = i;
            if (token == "{") {
                if (paren == none) {
                    if (init == none) init = i;
                    continue;
                }
                // Constructor initializer list may contain braced initializers.
                if (colon != none && (identifier(at(i - 1)) || at(i - 1) == ">")) continue;
                body = i;
                break;
            }
        }
        if (i >= limit) fail(first, "expected ';' or a function body");
        // A comma in an initializer must not hide a second field from the
        // processor. Also check prototypes, but not constructor initializers.
        if (body == none && at(first) != "using") {
            auto extra = comma(first, i);
            if (extra != i) {
                if (paren != none || at(first) == "typedef")
                    fail(extra, "declare functions and typedefs separately");
                variables(d, first, extra, i, owner);
                ++i;
                return;
            }
        }
        if (paren != none) {
            Index name = paren - 1;
            if (!identifier(at(name))) fail(name, "unsupported function declarator");
            if (name > first && at(name - 1) == "~") --name;
            if (name > first && at(name - 1) == "::")
                fail(name, "write member definitions inside their Cova class");
            d.kind = owner.empty() ? "function" : "method";
            d.name = slice(name, paren);
            const auto defaults = callable(d, first, name, paren, colon == none ? i : colon, owner);
            if (body == none) {
                // A pure virtual destructor still runs during derived destruction.
                if (!owner.empty() && at(name) == "~" && at(i-2) == "=" && at(i-1) == "0")
                    d.impl = definition(first, name, paren, i-2, owner, defaults, d.ns) + " = default;";
                d.header = slice(first, ++i);
                if (internal) fail(first, "a file-local function needs a body");
                return;
            }
            d.header_count = (colon == none ? body : colon) - first;
            i = end[body];
            string all = slice(first, i);
            if (internal) {
                d.kind = "local";
                d.header = slice(first, body) + ";";
                d.impl = definition(first, name, paren, body, owner, defaults) + " " + slice(body, i);
            } else if (header_body || (has_auto && !trailing)) {
                d.header_count = i - first;
                d.header = all;
            } else {
                d.header = slice(first, colon == none ? body : colon) + ";";
                d.impl = definition(first, name, paren, body, owner, defaults, d.ns) + " " + slice(body, i);
            }
            // The signature can change when moved out of line. The complete body
            // remains a verbatim suffix, even with braced constructor initializers.
            const auto& definition_text = d.impl.empty() ? d.header : d.impl;
            d.body_offset = definition_text.size() - (t[i - 1].end - t[body].begin);
            return;
        }
        const auto semi = i++;
        d.header = slice(first, i);
        if (at(first) == "using" || at(first) == "typedef") {
            if (at(first) == "using" && at(first + 2) != "=") {
                d.kind = "using";
                if (owner.empty()) {
                    Index k = first + 1;
                    bool wildcard = at(k) == "namespace";
                    if (wildcard) ++k;
                    auto q = qualified_name(k);
                    if (k != semi) fail(k, "unsupported using declaration");
                    p.units[uid].imports.push_back({d.ns, d.header, q, wildcard, p.decls.size()});
                }
            } else {
                d.kind = "alias";
                auto name = at(first) == "using" ? first + 1 : data_type(d.type, first + 1, semi);
                if (name == none || !identifier(at(name))) fail(first, "expected a type alias name");
                d.name = at(name);
                d.alias_name_index = name - first;
            }
            return;
        }
        const Index boundary = init == none ? semi : init;
        if (colon != none) {
            if (owner.empty() || colon + 1 >= boundary) fail(colon, "expected a bit-field width");
            d.bit_width = slice(colon + 1, boundary);
        }
        const auto name = data_type(d.type, first, colon == none ? boundary : colon, &d);
        if (name == none) {
            if (colon == none) fail(first, "expected a single named variable or function");
            d.kind = "padding"; // Unnamed bit-field, retained only for C++ layout.
            return;
        }
        d.name = at(name);
        if (init != none) d.initializer = slice(init + (at(init) == "="), semi);
        d.kind = owner.empty() ? "variable" : "field";
        if (!owner.empty()) return;
        if (internal) {
            d.kind = "local";
            d.impl = d.header;
            d.header.clear();
        } else if (at(first) == "constexpr") {
            // Preserve one inline object where supported. C++11/14 headers
            // use the usual internal linkage for namespace-scope constants.
            if (input != Input::host)
                d.header = "#if defined(__cpp_inline_variables)\ninline\n#endif\n" + d.header;
        } else if (!header_body && at(first) != "extern") {
            if (has_auto) fail(first, "global auto requires an inline definition");
            d.header_count = boundary - first;
            d.impl = d.header;
            d.header = "extern " + slice(first, boundary) + ";";
        }
    }

    // Private code is emitted verbatim. Collect namespace-scope imports only
    // for dependencies; they must never participate in public name lookup.
    void private_imports(Index i, Index limit, const string& ns) {
        for (; i < limit; i = end[i]) {
            if (at(i) != "using" && at(i) != "namespace") continue;
            Index k = i + 1;
            bool wildcard = at(i) == "using" && at(k) == "namespace";
            if (wildcard) ++k;
            if (at(k) == "::") ++k;
            if (identifier(at(k))) {
                ++k;
                while (k + 1 < limit && at(k) == "::" && identifier(at(k+1))) k += 2;
            }
            if (at(i) == "namespace" && at(k) == "{") {
                Index name = i + 1;
                private_imports(k+1, end[k]-1, name == k ? ns : qualify(ns, qualified_name(name)));
            } else if (at(i) == "using" && at(k) == ";" && k > i + 1) {
                Index name = i + 1 + wildcard;
                p.units[uid].private_imports.push_back({ns, {}, qualified_name(name), wildcard});
            }
        }
    }
    void validate_block(Index open, Index close) const {
        int depth = 0;
        for (Index j = open + 1; j < close; ++j) {
            if (at(j) != "#") continue;
            if (one(at(j + 1), {"if", "ifdef", "ifndef"})) ++depth;
            if (one(at(j + 1), {"else", "elif", "endif"}) && !depth)
                fail(j, "unmatched conditional in visibility block");
            if (at(j + 1) == "endif") --depth;
            j = end[j] - 1;
        }
        if (depth) fail(open, "unterminated conditional in visibility block");
    }

    void scope(Index i, Index limit, const string& ns, Decl* owner, bool global) {
        const auto first_decl = p.decls.size();
        if (owner) classes.push_back(owner);
        string access = owner && owner->kind == "class" ? "private" : "public";
        while (i < limit) {
            if (at(i) == ";") {
                ++i;
                continue;
            }
            const bool visibility = at(i) == "@" && at(i + 1) == "private_scope" && at(i + 2) == "{";
            if (at(i) == "@" && one(at(i + 1), {"public", "private"}) && at(i + 2) == "{")
                fail(i, "obsolete visibility block: write public code directly or use @private_scope");
            const bool anonymous = at(i) == "namespace" && at(i + 1) == "{";
            if (visibility || anonymous) {
                if (owner || input == Input::host)
                    fail(i, "visibility blocks require file or namespace scope");
                const Index open = i + (anonymous ? 1 : 2);
                const Index close = end[open] - 1;
                auto& unit = p.units[uid];
                private_imports(open + 1, close, ns);
                if (anonymous) {
                    unit.implementation_preamble.push_back(namespace_block(ns, slice(i, close + 1)));
                } else {
                    validate_block(open, close);
                    const auto body = src.substr(t[open].end, t[close].begin - t[open].end);
                    unit.implementation_preamble.push_back(namespace_block(ns, body));
                }
                i = close + 1;
                continue;
            }
            if (at(i) == "#") {
                const Index first = i;
                i = end[first];
                if (at(first+1) == "pragma" && at(first+2) == "once") continue;
                auto& unit = p.units[uid];
                // A leading public define must not force subsequent methods inline:
                // their bodies can refer to implementation-only helpers.
                const bool leading_define = at(first + 1) == "define" && p.decls.size() == first_decl &&
                    !undefined_macros.count(at(first + 2)); // Scoped macros must replay with their #undef.
                if (global && !unit.ordered && (at(first + 1) == "include" || leading_define)) {
                    unit.includes.push_back(slice(first, i));
                } else {
                    unit.ordered = true;
                    Decl line;
                    line.kind = "directive";
                    line.header = slice(first, i);
                    line.name = at(first + 1);
                    line.unit = uid;
                    line.access = access;
                    if (owner) owner->members.push_back(std::move(line));
                    else p.decls.push_back(std::move(line));
                }
                continue;
            }
            if (owner && one(at(i), {"public", "private", "protected"}) && at(i + 1) == ":") {
                access = at(i);
                i += 2;
                continue;
            }
            Decl d;
            const Index source_first = i;
            d.attrs = attributes(i);
            if (!d.attrs.empty()) {
                if (input == Input::host) fail(i, "unexpected @ in a host definition");
                if (input == Input::generated) fail(i, "processor output cannot introduce new annotations");
            }
            if (i >= limit) fail(i, "dangling annotation");
            d.ns = ns;
            d.file = file;
            d.source_file_id = source_file_id;
            d.unit = uid;
            d.line = t[i].line;
            d.access = access;
            if (at(i) == "namespace" && !owner) {
                if (!d.attrs.empty()) fail(i, "namespace annotations are unsupported");
                ++i;
                string nested = qualified_name(i);
                if (at(i) == "=") {
                    const auto start = source_first;
                    ++i;
                    qualified_name(i);
                    if (at(i) != ";") fail(i, "expected ';' after namespace alias");
                    p.units[uid].includes.push_back(namespace_block(ns, slice(start, ++i)));
                    continue;
                }
                if (at(i) != "{") fail(i, "expected a namespace block");
                scope(i + 1, end[i] - 1, qualify(ns, nested), nullptr, false);
                i = end[i];
                continue;
            }
            const Index begin = i;
            // Standalone macro invocations have no function declarator. Keep
            // the following access label outside the invocation (e.g. GDCLASS).
            if (at(i) == "template") {
                template_decl(d, i, limit);
            } else if (owner && identifier(at(i)) && at(i + 1) == "(" &&
                at(i) != owner->name && at(i) != "explicit" &&
                at(i).find_first_of("abcdefghijklmnopqrstuvwxyz") == string::npos &&
                (one(at(end[i + 1]), {"public", "private", "protected", ";"}) ||
                 end[i + 1] == limit)) {
                d.kind = "macro";
                i = end[i + 1];
                if (at(i) == ";") ++i;
                d.header = slice(begin, i);
            } else if ((at(i) == "static_assert" && at(i + 1) == "(") ||
                       (owner && at(i) == "friend" && record(at(i + 1)))) {
                d.kind = at(i) == "friend" ? "friend" : "raw";
                while (i < limit && at(i) != ";") i = end[i];
                if (i == limit) fail(begin, "expected ';' after declaration");
                d.header = slice(begin, ++i);
            } else if (record(at(i)) || at(i) == "enum") {
                Index first = i;
                d.kind = at(i++);
                if (d.kind == "enum" && record(at(i))) ++i;
                // Alignment specifiers belong to the declaration, not the type name.
                while (record(d.kind) && at(i) == "alignas" && at(i+1) == "(") i = end[i+1];
                if (!identifier(at(i))) fail(i, "expected a type name");
                d.name = at(i++);
                if (record(d.kind) && at(i) == ";") {
                    d.kind = "forward";
                    d.header = slice(first, ++i);
                } else if (!owner && record(d.kind) && at(i) == "::") {
                    // Private nested type defined after its enclosing class.
                    while (i < limit && at(i) != "{") i = end[i];
                    if (i >= limit || at(end[i]) != ";") fail(first, "expected nested type body");
                    i = end[i] + 1;
                    if (at(first + 4) != "::") {
                        const auto& nested = at(first + 3);
                        for (auto& outer : p.decls) {
                            if (outer.unit != uid || outer.ns != ns || outer.name != d.name ||
                                !record(outer.kind)) continue;
                            if (std::none_of(outer.members.begin(), outer.members.end(),
                                             [&](const Decl& m) { return m.name == nested; })) {
                                Decl forward;
                                forward.kind = "forward";
                                forward.name = nested;
                                forward.header = d.kind + " " + nested + ";";
                                forward.access = outer.kind == "class" ? "private" : "public";
                                forward.unit = uid;
                                outer.members.insert(outer.members.begin(), std::move(forward));
                            }
                            break;
                        }
                    }
                    d.kind = "nested_definition";
                    d.impl = slice(first, i);
                    d.name.clear();
                } else {
                    while (i < limit && at(i) != "{" && at(i) != ";") i = end[i];
                    if (i >= limit || at(i) != "{")
                        fail(first, "expected type body; forward declarations are generated automatically");
                    const auto b = i;
                    i = end[i];
                    if (at(i) != ";") fail(i, "expected ';' after type");
                    ++i;
                    if (d.kind == "enum" || input == Input::host) {
                        d.header = slice(first, i); // Keep the original host declaration verbatim.
                    } else {
                        d.header_count = b - first;
                        d.header = slice(first, b);
                        d.bases = base_specs(first + 2, b, d.kind == "struct");
                        scope(b + 1, end[b] - 1, ns, &d, false);
                    }
                }
            } else
                ordinary(d, i, limit, owner ? owner->name : "");
            if (classes.size() > 1 && !d.attrs.empty())
                fail(begin, "nested member annotations are not exposed by the processor SDK");
            if (d.kind == "group") {
                auto& target = owner ? owner->members : p.decls;
                for (auto& item : d.members) target.push_back(std::move(item));
                continue;
            }
            if (d.kind == "using" && !d.attrs.empty())
                fail(begin, "annotations require a type alias; using declarations and directives are not annotatable");
            d.source_begin = t[source_first].begin;
            d.source_end = i > source_first ? t[i - 1].end : d.source_begin;
            const Index stop = input != Input::host && record(d.kind) ? begin + d.header_count : i;
            if (!d.header_count && !d.header.empty()) d.header_count = stop - begin;
            d.tokens.reserve(stop - begin);
            for (Index k = begin; k < stop; ++k) d.tokens.push_back(t[k].text);
            if (owner)
                owner->members.push_back(std::move(d));
            else if (input == Input::host || d.kind != "using")
                p.decls.push_back(std::move(d));
        }
        if (owner) classes.pop_back();
    }

public:
    Parser(Project& p_, size_t u, const string& s, const string& display, Input kind)
        : p(p_), input(kind), uid(u), src(s), source_file_id(p.sources.size()), file(display), t(lex(src, file)), end(t.size()),
          count(t.size()) {
        p.sources.push_back(src);
        for (Index i = 0; i < count; ++i) end[i] = i + 1;
        match();
    }
    void run(const string& ns, const string& owner) {
        if (owner.empty())
            scope(0, count, ns, nullptr, true);
        else {
            auto it = p.named.find(owner);
            if (it == p.named.end() || !record(p.decls[it->second].kind))
                fail(0, "unknown member target " + owner);
            auto& d = p.decls[it->second];
            scope(0, count, d.ns, &d, false);
        }
    }
};
} // namespace

void Project::index_types(size_t first, Input input) {
    for (size_t i = first; i < decls.size(); ++i) {
        const auto& d = decls[i];
        for (auto ns = d.ns; !ns.empty(); ns = parent_scope(ns)) namespaces.insert(ns);
        if (!record(d.kind) && d.kind != "enum" && d.kind != "alias" &&
            d.kind != "template_type") continue;
        auto [iter, ok] = named.emplace(d.key(), i);
        if (!ok && units[d.unit].ordered && decls[iter->second].unit == d.unit) continue;
        if (!ok) {
            const char* message = input == Input::host ? "duplicate host type " : "duplicate type ";
            error(d.origin(), message + d.key() + " (first defined at " + decls[iter->second].origin() + ")");
        }
    }
}
void parse(Project& p, size_t u, const string& code, const string& file, Input input, string ns,
           const string& owner) {
    const auto start = p.decls.size();
    Parser(p, u, code, file, input).run(ns, owner);
    p.index_types(start, input);
}
} // namespace covac

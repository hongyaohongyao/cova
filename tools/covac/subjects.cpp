#include "cst.hpp"
#include <cctype>
namespace covac {
using namespace cst;
static Attribute metadata(const Tree &tree, Node tag, const string &name) {
    Attribute result{name, {}, tree.where(tag)};
    auto args = field(tag, "arguments");
    if (ts_node_is_null(args))
        return result;
    std::set<string> keys;
    for (uint32_t i = 0; i < ts_node_named_child_count(args); ++i) {
        auto value = ts_node_named_child(args, i);
        if (ts_node_is_extra(value))
            continue;
        if (!result.args.empty())
            result.args += ", ";
        auto left = field(value, "left");
        auto right = field(value, "right");
        if (ts_node_symbol(value) == symbol("assignment_expression") && !ts_node_is_null(left) &&
            !ts_node_is_null(right)) {
            auto key = string(tree.text(left));
            if (ts_node_symbol(left) != symbol("identifier") || !keys.insert(key).second)
                error(tree.where(left), "invalid or duplicate annotation key");
            result.args += "::cova::detail::ArgumentKey{\"" + key + "\"} = ";
            value = right;
        }
        result.args += tree.text(value);
    }
    return result;
}

namespace {
// Borrowed CST view. All offsets refer to the original UTF-8 buffer.
struct Syntax {
    Node n{};
    explicit operator bool() const { return !ts_node_is_null(n); }
    View kind() const { return *this ? ts_node_type(n) : ""; }
    size_t begin() const { return *this ? ts_node_start_byte(n) : string::npos; }
    size_t end() const { return *this ? ts_node_end_byte(n) : string::npos; }
    Syntax get(View key) const { return *this ? Syntax{field(n, key)} : Syntax{}; }
    Syntax child(uint32_t i = 0) const { return *this ? Syntax{ts_node_named_child(n, i)} : Syntax{}; }
    Syntax next() const { return *this ? Syntax{ts_node_next_sibling(n)} : Syntax{}; }
    template <class F> void each(F f, bool all = false) const {
        if (!*this)
            return;
        auto count = ts_node_child_count(n);
        for (uint32_t i = 0; i < count; ++i) {
            Syntax x{ts_node_child(n, i)};
            if (!ts_node_is_extra(x.n) && (all || ts_node_is_named(x.n)))
                f(x);
        }
    }
    Syntax find(View k) const {
        Syntax match;
        each(
            [&](Syntax x) {
                if (!match && x.kind() == k)
                    match = x;
            },
            true);
        return match;
    }
};
string clean(View s) {
    const auto a = s.find_first_not_of(" \t\r\n");
    return a == View::npos ? "" : string(s.substr(a, s.find_last_not_of(" \t\r\n") - a + 1));
}
Syntax inner(Syntax x) {
    auto d = x.get("declarator");
    if (d)
        return d;
    if (x.kind().ends_with("reference_declarator") || x.kind().ends_with("parenthesized_declarator"))
        return x.child();
    return {};
}
struct Shape {
    Syntax id, fn;
    vector<Syntax> chain;
    bool grouped = false;
    explicit Shape(Syntax d) {
        for (; d; d = inner(d)) {
            chain.push_back(d);
            if (d.kind().ends_with("function_declarator"))
                fn = d;
            if (d.kind().ends_with("parenthesized_declarator"))
                grouped = true;
            id = d;
        }
    }
};
struct Lower {
    Context &ctx;
    Project &p;
    size_t uid, buffer, offset;
    Input input;
    string code;
    Unit &unit;
    std::map<size_t, vector<Node>> attached;
    string range(size_t a, size_t b) const { return clean(View(code).substr(a, b - a)); }
    string text(Syntax x) const { return x ? range(x.begin(), x.end()) : ""; }
    [[noreturn]] void fail(Syntax x, const string &msg) const { error(ctx.syntax.where(x.n), msg); }
    string argument(Syntax x) const {
        auto a = x.find("("), b = x.find(")");
        return a && b ? range(a.end(), b.begin()) : "";
    }
    static bool simple(Syntax t) {
        return t.kind() == "type_identifier" || (t.kind() == "qualified_identifier" && simple(t.get("name")));
    }
    void type(TypeSpec &t, Syntax n, const Shape &shape) {
        auto base = n.get("type");
        if (!base)
            return;
        t.name = text(base);
        if (simple(base))
            t.id = t.name;
        size_t start = base.begin(), end = base.end();
        auto cv = [&](Syntax x, TypeSpec::Cv &c) {
            const auto v = text(x);
            c.is_const |= v == "const";
            c.is_volatile |= v == "volatile";
            if (v == "const" || v == "volatile") {
                start = std::min(start, x.begin());
                end = std::max(end, x.end());
            }
        };
        n.each([&](Syntax x) {
            if (x.kind() == "type_qualifier")
                cv(x, t.object);
        });
        for (auto x : shape.chain) {
            auto k = x.kind();
            if (k.ends_with("array_declarator")) {
                t.array_dimensions.insert(t.array_dimensions.begin(), text(x.get("size")));
            } else if (k.ends_with("pointer_declarator")) {
                t.pointers.emplace_back();
                x.each([&](Syntax q) {
                    if (q.kind() == "type_qualifier")
                        cv(q, t.pointers.back());
                });
                const auto sub = inner(x);
                end = sub ? sub.begin() : x.end();
            } else if (k.ends_with("reference_declarator")) {
                t.reference = x.find("&&") ? TypeSpec::Ref::rvalue : TypeSpec::Ref::lvalue;
                const auto sub = inner(x);
                end = sub ? sub.begin() : x.end();
            }
        }
        if (shape.grouped || (!shape.chain.empty() && shape.chain.front().get("scope"))) {
            t.is_partial = true;
            auto last = shape.chain.front().end();
            bool named = shape.id.kind() == "identifier" || shape.id.kind() == "field_identifier";
            t.spelling = named ? clean(string(View(code).substr(start, shape.id.begin() - start)) +
                                       string(View(code).substr(shape.id.end(), last - shape.id.end())))
                               : range(start, last);
            if (shape.fn || shape.chain.front().get("scope")) {
                t.name.clear();
                t.id.clear();
            }
            return;
        }
        t.spelling = range(start, end);
        for (auto &dim : t.array_dimensions)
            t.spelling += "[" + dim + "]";
    }
    void specifiers(Decl &d, Syntax n, Syntax fn) {
        static const std::map<View, bool Decl::*> flags{
            {"static", &Decl::is_static},       {"virtual", &Decl::is_virtual},
            {"override", &Decl::is_override},   {"final", &Decl::is_final},
            {"mutable", &Decl::is_mutable},     {"constexpr", &Decl::is_constexpr},
            {"inline", &Decl::is_inline},       {"thread_local", &Decl::is_thread_local},
            {"consteval", &Decl::is_consteval}, {"const", &Decl::is_const},
            {"volatile", &Decl::is_volatile},   {"&", &Decl::is_lvalue_qualified},
            {"&&", &Decl::is_rvalue_qualified}};
        auto read = [&](Syntax x) {
            auto k = x.kind();
            if (k == "noexcept") {
                d.is_noexcept = true;
                d.noexcept_expression = argument(x);
            }
            if (k == "explicit_function_specifier") {
                d.is_explicit = true;
                d.explicit_expression = argument(x);
            }
            if (k == "default_method_clause")
                d.is_defaulted = true;
            if (k == "delete_method_clause")
                d.is_deleted = true;
            if (k == "pure_virtual_clause")
                d.is_pure_virtual = true;
            if (k == "virtual" || k.ends_with("_specifier") || k.ends_with("_qualifier")) {
                auto it = flags.find(text(x));
                if (it != flags.end())
                    d.*(it->second) = true;
            }
        };
        n.each(read, true);
        if (fn) {
            d.is_const = d.is_volatile = false;
            fn.each(read, true);
        }
    }
    void bases(Decl &d, Syntax n) {
        BaseSpec b;
        n.each(
            [&](Syntax x) {
                auto k = x.kind();
                if (k == "virtual")
                    b.is_virtual = true;
                else if (k == "access_specifier")
                    b.access = text(x);
                else if (ts_node_is_named(x.n) && k != "attribute_declaration") {
                    if (b.access.empty())
                        b.access = d.kind == "class" ? "private" : "public";
                    b.name = b.spelling = text(x);
                    auto leaf = x;
                    while (leaf.get("name"))
                        leaf = leaf.get("name");
                    b.name = text(leaf);
                    if (simple(x)) {
                        b.id = b.spelling;
                        std::erase_if(b.id, [](unsigned char ch) { return std::isspace(ch); });
                    } else
                        b.is_partial = true;
                    d.bases.push_back(b);
                    b = {};
                }
            },
            true);
    }
    struct Use {
        bool body = false, pointer = false, templ = false, smart = false, call = false;
        string prefix;
    };
    void references(Decl &d, Syntax x, size_t split, Use use) {
        const auto k = x.kind();
        if (k == "annotation" || k == "attribute_declaration" || k == "string_literal" ||
            k == "raw_string_literal")
            return;
        if (k == "compound_statement" || k == "initializer_list" || k == "field_initializer_list")
            use.body = true;
        if (k == "qualified_identifier") {
            auto scope = x.get("scope");
            if (scope)
                references(d, scope, split, use);
            auto name = x.get("name");
            if (name) {
                use.prefix += text(scope) + "::";
                references(d, name, split, use);
            }
            return;
        }
        if (k == "template_argument_list") {
            use.templ = true;
            use.pointer = false;
        }
        if (k == "identifier" || k == "type_identifier" || k == "namespace_identifier") {
            auto parent = Syntax{ts_node_parent(x.n)};
            auto role = parent.get("declarator");
            if (role.begin() == x.begin() && role.end() == x.end())
                return;
            if (parent.get("name").begin() == x.begin() &&
                (parent.kind().ends_with("_specifier") || parent.kind() == "alias_declaration"))
                return;
            auto id = text(x);
            bool scope = parent.kind() == "qualified_identifier" && parent.get("scope").begin() == x.begin();
            d.uses.push_back({id, use.prefix + id, x.begin() >= split, use.body,
                              use.pointer || parent.kind() == "pointer_declarator", use.templ, use.smart,
                              use.call, scope});
            return;
        }
        auto typeNode = x.get("type");
        auto decl = x.get("declarator");
        if (decl.kind() == "init_declarator")
            decl = inner(decl);
        x.each([&](Syntax child) {
            auto sub = use;
            if (child.begin() == typeNode.begin()) {
                sub.pointer = decl.kind().ends_with("pointer_declarator") ||
                              decl.kind().ends_with("reference_declarator") ||
                              decl.kind().ends_with("parenthesized_declarator") ||
                              inner(decl).kind() == "parenthesized_declarator";
            }
            if (child.kind() == "template_argument_list") {
                auto name = use.prefix + text(x.get("name"));
                sub.smart = name == "std::shared_ptr" || name == "std::weak_ptr" || name == "std::unique_ptr";
                sub.prefix.clear();
            }
            if (k == "call_expression" && child.begin() == x.get("function").begin())
                sub.call = true;
            references(d, child, split, sub);
        });
    }
    void callable(Decl &d, Syntax n, const Shape &sh, const string &path, Decl *owner) {
        auto fn = sh.fn, id = sh.id, body = n.get("body"), init = n.find("field_initializer_list");
        d.kind = owner ? "method" : "function";
        if (id.kind() == "qualified_identifier")
            fail(id, "write member definitions inside their Cova class");
        d.name = text(id);
        d.is_constructor = owner && d.name == owner->name;
        d.is_destructor = id.kind() == "destructor_name";
        d.is_pure_virtual |= text(n.get("default_value")) == "0";
        auto trailing = fn.find("trailing_return_type").child();
        if (trailing)
            type(d.type, trailing, Shape(trailing.get("declarator")));
        else
            type(d.type, n, sh);
        vector<Syntax> cuts;
        fn.get("parameters").each([&](Syntax param) {
            if (text(param) == "void")
                return;
            ParameterSpec v;
            Shape ps(param.get("declarator"));
            if (ps.id.kind() == "identifier")
                v.name = text(ps.id);
            type(v.type, param, ps);
            auto value = param.get("default_value");
            if (value) {
                d.has_default_argument = true;
                v.default_value = text(value);
                cuts.push_back(param);
            }
            d.parameters.push_back(std::move(v));
        });
        const bool local = !owner && d.is_static;
        const bool in_header = d.is_inline || d.is_constexpr || d.is_consteval ||
                               (!trailing && text(n.get("type")) == "auto") || id.kind() == "operator_cast";
        if (!body && !(d.is_destructor && d.is_pure_virtual))
            return;
        if (body && in_header && !local) {
            d.body_offset = body.begin() - n.begin();
            return;
        }
        if (local)
            d.kind = "local";
        auto boundary = init ? init : body;
        if (body)
            d.header = range(n.begin(), boundary.begin()) + ";";
        auto cursor = n.begin();
        string prefix;
        n.each(
            [&](Syntax x) {
                if (owner && (x.kind() == "virtual" || x.kind() == "explicit_function_specifier" ||
                              (x.kind() == "storage_class_specifier" && text(x) == "static"))) {
                    prefix += range(cursor, x.begin());
                    cursor = x.end();
                }
            },
            true);
        prefix += range(cursor, id.begin());
        auto &def = d.definition;
        def.kind = Decl::Definition::Kind::callable;
        def.scope = local ? path : path.empty() ? d.ns : qualify(d.ns, path);
        def.result = prefix;
        def.trailing = !local && !prefix.empty() && prefix != "auto" && !d.ns.empty();
        if (owner && d.ns.empty() && !trailing && simple(n.get("type")) && n.get("type").begin() >= cursor)
            def.nested_type = n.get("type").begin() - cursor;
        cursor = id.begin();
        for (auto cut : cuts) {
            auto keep = View(code).substr(cursor, cut.find("=").begin() - cursor);
            def.declarator += keep.substr(0, keep.find_last_not_of(" \t") + 1);
            cursor = cut.end();
        }
        fn.each([&](Syntax x) {
            if (x.kind() == "virtual_specifier") {
                def.declarator += View(code).substr(cursor, x.begin() - cursor);
                cursor = x.end();
            }
        });
        def.declarator += View(code).substr(cursor, fn.end() - cursor);
        def.declarator = clean(def.declarator);
        def.initializer = text(init);
        if (!body)
            return;
        def.body = text(body);
        d.body_offset = body.begin() - n.begin();
        references(d, n, boundary.begin(), {});
    }
    void variable(Decl &d, Syntax n, const Shape &sh, Decl *owner) {
        auto x = n.get("declarator");
        auto value = x.get("value");
        if (!value)
            value = n.get("default_value");
        d.name = text(sh.id);
        type(d.type, n, sh);
        d.initializer = text(value);
        d.kind = owner ? "field" : "variable";
        auto bits = n.find("bitfield_clause");
        if (bits) {
            d.bit_width = text(bits.child());
            if (!sh.id)
                d.kind = "padding";
        }
        if (owner)
            return;
        if (d.is_static) {
            d.kind = "local";
            d.definition.kind = Decl::Definition::Kind::internal;
        } else if (d.is_constexpr) {
            if (input != Input::host)
                d.definition.kind = Decl::Definition::Kind::constant;
        } else if (!d.is_inline && text(n.find("storage_class_specifier")) != "extern") {
            if (text(n.get("type")) == "auto")
                fail(n, "global auto requires an inline definition");
            d.definition.kind = Decl::Definition::Kind::global;
            d.definition.declarator =
                range(n.begin(), x.kind() == "init_declarator" ? inner(x).end() : x.end()) + ";";
            references(d, n, value.begin(), {});
        }
    }
    void ordinary(Decl &d, Syntax n, const string &path, Decl *owner) {
        Shape sh(n.get("declarator"));
        if (n.get("declarator").kind() == "operator_cast") {
            auto cast = n.get("declarator");
            d.kind = "method";
            d.name = range(cast.begin(), inner(cast).begin());
            specifiers(d, n, inner(cast));
            type(d.type, cast, Shape(Syntax{}));
            if (n.get("body"))
                d.body_offset = n.get("body").begin() - n.begin();
            return;
        }
        if (sh.grouped) {
            if (std::count_if(sh.chain.begin(), sh.chain.end(),
                              [](Syntax x) { return x.kind() == "function_declarator"; }) > 1)
                fail(n, "unsupported nested declarator");
            sh.fn = {};
        }
        specifiers(d, n, sh.fn);
        if (sh.fn)
            callable(d, n, sh, path, owner);
        else if (n.get("declarator") || n.find("bitfield_clause"))
            variable(d, n, sh, owner);
        else
            d.kind = "raw";
    }
    void import(Syntax n, const string &ns, bool hidden) {
        auto &list = hidden ? unit.private_imports : unit.imports;
        list.push_back({ns, text(n), text(n.child()), bool(n.find("namespace")), p.decls.size()});
    }
    void privateImports(Syntax body, const string &ns) {
        body.each([&](Syntax x) {
            if (x.kind() == "using_declaration")
                import(x, ns, true);
            if (x.kind() == "namespace_definition")
                privateImports(x.get("body"), qualify(ns, text(x.get("name"))));
        });
    }
    void visit(Syntax block, const string &ns, const string &path, Decl *owner) {
        string access = owner && owner->kind == "class" ? "private" : "public";
        block.each([&](Syntax n) {
            if (n.kind() == "field_declaration" && !n.get("declarator") &&
                n.get("type").kind().ends_with("_specifier") && n.get("type").get("name"))
                n = n.get("type");
            auto k = n.kind();
            if (k == "access_specifier") {
                access = text(n);
                return;
            }
            auto body = n.get("body");
            auto &target = owner ? owner->members : p.decls;
            if (k == "annotation_block" || (k == "namespace_definition" && !n.get("name"))) {
                if (owner || input == Input::host)
                    fail(n, "visibility blocks require file or namespace scope");
                privateImports(body, ns);
                unit.implementation_preamble.push_back(namespace_block(
                    ns, k == "annotation_block" ? code.substr(body.begin() + 1, body.end() - body.begin() - 2)
                                                : text(n)));
                return;
            }
            if (k == "namespace_definition") {
                visit(body, qualify(ns, text(n.get("name"))), "", nullptr);
                return;
            }
            if (k == "namespace_alias_definition") {
                unit.includes.push_back(namespace_block(ns, text(n)));
                return;
            }
            Decl d;
            d.unit = uid;
            d.source_file_id = buffer;
            d.file = ctx.syntax.file;
            d.ns = ns;
            d.access = access;
            d.source_begin = n.begin() - offset;
            d.source_end = n.end() - offset;
            d.line = int(ts_node_start_point(n.n).row) + 1 - (offset ? 1 : 0);
            d.header = text(n);
            if (k == "annotation") {
                d.name = ctx.name(n.n);
                if (!d.header.starts_with("#"))
                    return;
                if (ctx.public_includes.contains(n.begin()) && !owner && ns.empty() && !unit.ordered) {
                    unit.includes.push_back(d.header);
                    return;
                }
                unit.ordered = true;
                d.kind = "directive";
                target.push_back(std::move(d));
                return;
            }
            auto actions = ctx.actions.extract(n.begin());
            if (actions)
                for (auto &action : actions.mapped())
                    action(d);
            auto attributes = attached.extract(n.begin());
            if (attributes)
                for (auto tag : attributes.mapped()) {
                    auto name = ctx.name(tag);
                    d.source_begin = std::min(d.source_begin, size_t(ts_node_start_byte(tag)) - offset);
                    d.attrs.push_back(metadata(ctx.syntax, tag, name));
                }
            auto end = n.end();
            if (n.next().kind() == ";") {
                end = n.next().end();
                d.header = range(n.begin(), end);
                d.source_end = end - offset;
            }
            if (k == "struct_specifier" || k == "class_specifier" || k == "enum_specifier") {
                d.name = text(n.get("name"));
                d.kind = string(k.substr(0, k.find('_')));
                if (!body)
                    d.kind = "forward";
                else if (n.get("name").kind() == "qualified_identifier" && !owner) {
                    auto outer = text(n.get("name").get("scope")), nested = text(n.get("name").get("name"));
                    for (auto &cls : p.decls)
                        if (cls.unit == uid && cls.ns == ns && cls.name == outer) {
                            if (std::none_of(cls.members.begin(), cls.members.end(),
                                             [&](auto &m) { return m.name == nested; })) {
                                Decl f;
                                f.kind = "forward";
                                f.name = nested;
                                f.header = d.kind + " " + nested + ";";
                                f.access = cls.kind == "class" ? "private" : "public";
                                f.unit = uid;
                                cls.members.push_back(f);
                            }
                        }
                    d.kind = "nested_definition";
                    d.definition.kind = Decl::Definition::Kind::internal;
                    d.name.clear();
                } else if (record(d.kind) && input != Input::host) {
                    d.header = range(n.begin(), body.begin());
                    bases(d, n.find("base_class_clause"));
                    visit(body, ns, qualify(path, d.name), &d);
                    n.each([&](Syntax c) {
                        if (c.begin() != body.begin())
                            references(d, c, string::npos, {});
                    });
                    target.push_back(std::move(d));
                    return;
                }
            } else if (k == "using_declaration") {
                d.kind = "using";
                if (!owner) {
                    import(n, ns, false);
                    if (input != Input::host)
                        return;
                }
            } else if (k == "alias_declaration" || k == "type_definition") {
                d.kind = "alias";
                auto t = k == "alias_declaration" ? n.get("type") : n;
                d.name = k == "alias_declaration" ? text(n.get("name")) : text(Shape(n.get("declarator")).id);
                if (simple(t.get("type")) &&
                    (!t.get("declarator") || t.get("declarator").kind() == "type_identifier"))
                    d.alias_target = text(t.get("type"));
            } else if (k == "template_declaration") {
                d.kind = "template";
                n.each([&](Syntax c) {
                    if (c.kind() == "class_specifier" || c.kind() == "struct_specifier" ||
                        c.kind() == "alias_declaration") {
                        if (c.get("name").kind() != "template_type") {
                            d.kind = "template_type";
                            d.name = text(c.get("name"));
                        }
                    } else if (c.get("declarator"))
                        d.name = text(Shape(c.get("declarator")).id);
                });
            } else if (k == "friend_declaration")
                d.kind = "friend";
            else if (k == "field_declaration" || k == "declaration" || k == "function_definition")
                ordinary(d, n, path, owner);
            else
                d.kind = "raw";
            if (d.uses.empty())
                references(d, n, string::npos, {});
            target.push_back(std::move(d));
        });
    }
};
} // namespace
void parse_source(Project &p, size_t unit, const string &source, const string &file, Input input, string ns,
                  const string &owner) {
    // Parse generated members in class context, including access labels and constructors.
    const string prefix = owner.empty() ? "" : "struct CovaGenerated {\n";
    const string wrapped = owner.empty() ? "" : prefix + source + "\n};";
    Context c(owner.empty() ? source : wrapped, file);
    c.collect(c.syntax.root());
    expand(c);
    const auto start = p.decls.size(), buffer = p.sources.size();
    p.sources.push_back(source);
    Lower lower{c, p, unit, buffer, prefix.size(), input, c.apply(), p.units[unit], {}};
    for (auto &subject : c.subjects) {
        for (auto tag : subject.attributes) {
            if (input == Input::generated)
                error(c.syntax.where(tag), "processors may not introduce new annotations");
            if (input != Input::business)
                error(c.syntax.where(tag), "unsupported annotation target");
            lower.attached[ts_node_start_byte(subject.node)].push_back(tag);
        }
    }
    Syntax root{c.syntax.root()};
    if (owner.empty())
        lower.visit(root, ns, "", nullptr);
    else {
        auto &cls = p.decls.at(p.named.at(owner));
        lower.visit(root.child().get("body"), cls.ns, cls.name, &cls);
    }
    if (!lower.attached.empty() || !c.actions.empty())
        error(file, "unsupported annotation target");
    p.index_types(start, input);
}
} // namespace covac

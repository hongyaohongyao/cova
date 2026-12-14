#include "pipeline.hpp"
#include "schema.hpp"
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
    Form kind() const { return *this ? form(n) : Form::Other; }
    Form token() const { return *this && ts_node_child_count(n) ? form(ts_node_child(n, 0)) : kind(); }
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
    Syntax find(Form k) const {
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
    if (x.kind() == Form::Ref || x.kind() == Form::Group)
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
            if (d.kind() == Form::Function)
                fn = d;
            if (d.kind() == Form::Group)
                grouped = true;
            id = d;
        }
    }
};
struct SubjectMapper {
    Context &ctx;
    Project &p;
    size_t uid, buffer, offset;
    Input input;
    string code;
    Unit &unit;
    std::map<size_t, vector<Node>> attached;
    View slice(size_t a, size_t b) const {
        auto start = ctx.translated(a);
        return View(code).substr(start, ctx.translated(b) - start);
    }
    string range(size_t a, size_t b) const { return clean(slice(a, b)); }
    string text(Syntax x) const { return x ? range(x.begin(), x.end()) : ""; }
    [[noreturn]] void fail(Syntax x, const string &msg) const { error(ctx.syntax.where(x.n), msg); }
    string argument(Syntax x) const {
        auto a = x.find(Form::Open), b = x.find(Form::Close);
        return a && b ? range(a.end(), b.begin()) : "";
    }
    Name nameOf(Syntax x) const {
        Name result;
        auto collect = [&](auto &&self, Syntax node) -> void {
            if (!node)
                return;
            if (node.kind() == Form::QualifiedIdentifier) {
                auto scope = node.get("scope");
                if (scope)
                    self(self, scope);
                else
                    result.global = true;
                self(self, node.get("name"));
            } else if (node.kind() == Form::NestedNamespaceSpecifier) {
                node.each([&](Syntax child) { self(self, child); });
            } else
                result.parts.push_back(text(node));
        };
        collect(collect, x);
        return result;
    }
    // Primitive and number literals are opaque terminals in tree-sitter-cpp.
    enum class Atom { Other, Void, Zero };
    Atom atom(Syntax x) const {
        static const std::map<std::pair<Form, View>, Atom> terminals{{{Form::Primitive, "void"}, Atom::Void},
                                                                     {{Form::Number, "0"}, Atom::Zero}};
        auto it = terminals.find({x.kind(), ctx.syntax.text(x.n)});
        return it == terminals.end() ? Atom::Other : it->second;
    }
    static bool simple(Syntax t) {
        return t.kind() == Form::TypeIdentifier ||
               (t.kind() == Form::QualifiedIdentifier && simple(t.get("name")));
    }
    void type(TypeSpec &t, Syntax n, const Shape &shape) {
        auto base = n.get("type");
        if (!base)
            return;
        t.name = text(base);
        if (simple(base))
            t.id = nameOf(base);
        size_t start = base.begin(), end = base.end();
        static const std::map<Form, bool TypeSpec::Cv::*> qualifiers{
            {Form::Const, &TypeSpec::Cv::is_const}, {Form::Volatile, &TypeSpec::Cv::is_volatile}};
        auto cv = [&](Syntax x, TypeSpec::Cv &c) {
            if (auto it = qualifiers.find(x.token()); it != qualifiers.end()) {
                c.*(it->second) = true;
                start = std::min(start, x.begin());
                end = std::max(end, x.end());
            }
        };
        n.each([&](Syntax x) {
            if (x.kind() == Form::Qualifier)
                cv(x, t.object);
        });
        struct Modifier {
            TypeSpec &t;
            size_t &end;
            const SubjectMapper &mapper;
            decltype(cv) &qualify;
            void boundary(Syntax x) const {
                auto sub = inner(x);
                end = sub ? sub.begin() : x.end();
            }
            void array(Syntax x) const {
                t.array_dimensions.insert(t.array_dimensions.begin(), mapper.text(x.get("size")));
            }
            void pointer(Syntax x) const {
                auto &ptr = t.pointers.emplace_back();
                x.each([&](Syntax q) {
                    if (q.kind() == Form::Qualifier)
                        qualify(q, ptr);
                });
                boundary(x);
            }
            void reference(Syntax x) const {
                t.reference = x.find(Form::DoubleAmp) ? TypeSpec::Ref::rvalue : TypeSpec::Ref::lvalue;
                boundary(x);
            }
        } modifier{t, end, *this, cv};
        static const std::map<Form, void (Modifier::*)(Syntax) const> modifiers{
            {Form::Array, &Modifier::array},
            {Form::Pointer, &Modifier::pointer},
            {Form::Ref, &Modifier::reference}};
        for (auto x : shape.chain)
            if (auto rule = modifiers.find(x.kind()); rule != modifiers.end())
                (modifier.*rule->second)(x);
        if (shape.grouped || (!shape.chain.empty() && shape.chain.front().get("scope"))) {
            t.is_partial = true;
            auto last = shape.chain.front().end();
            bool named = shape.id.kind() == Form::Identifier || shape.id.kind() == Form::FieldIdentifier;
            t.spelling =
                named ? clean(string(slice(start, shape.id.begin())) + string(slice(shape.id.end(), last)))
                      : range(start, last);
            if (shape.fn || shape.chain.front().get("scope")) {
                t.name.clear();
                t.id = {};
            }
            return;
        }
        t.spelling = range(start, end);
        for (auto &dim : t.array_dimensions)
            t.spelling += "[" + dim + "]";
    }
    void specifiers(Decl &d, Syntax n, Syntax fn) {
        static const std::map<Form, bool Decl::*> flags{{Form::Static, &Decl::is_static},
                                                        {Form::Virtual, &Decl::is_virtual},
                                                        {Form::Override, &Decl::is_override},
                                                        {Form::Final, &Decl::is_final},
                                                        {Form::Mutable, &Decl::is_mutable},
                                                        {Form::Constexpr, &Decl::is_constexpr},
                                                        {Form::Inline, &Decl::is_inline},
                                                        {Form::ThreadLocal, &Decl::is_thread_local},
                                                        {Form::Consteval, &Decl::is_consteval},
                                                        {Form::Const, &Decl::is_const},
                                                        {Form::Volatile, &Decl::is_volatile},
                                                        {Form::Amp, &Decl::is_lvalue_qualified},
                                                        {Form::DoubleAmp, &Decl::is_rvalue_qualified},
                                                        {Form::DefaultClause, &Decl::is_defaulted},
                                                        {Form::DeleteClause, &Decl::is_deleted},
                                                        {Form::PureClause, &Decl::is_pure_virtual},
                                                        {Form::Explicit, &Decl::is_explicit},
                                                        {Form::Noexcept, &Decl::is_noexcept}};
        static const std::map<Form, string Decl::*> expressions{{Form::Explicit, &Decl::explicit_expression},
                                                                {Form::Noexcept, &Decl::noexcept_expression}};
        static const std::set<Form> wrappers{Form::Storage, Form::Qualifier, Form::VirtualSpecifier,
                                             Form::RefQualifier};
        auto read = [&](Syntax x) {
            auto k = wrappers.contains(x.kind()) ? x.token() : x.kind();
            if (auto it = flags.find(k); it != flags.end())
                d.*(it->second) = true;
            if (auto it = expressions.find(k); it != expressions.end())
                d.*(it->second) = argument(x);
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
                if (k == Form::Virtual)
                    b.is_virtual = true;
                else if (k == Form::AccessSpecifier)
                    b.access = text(x);
                else if (ts_node_is_named(x.n) && k != Form::AttributeDeclaration) {
                    if (b.access.empty())
                        b.access = d.kind == Kind::Class ? "private" : "public";
                    b.name = b.spelling = text(x);
                    auto leaf = x;
                    while (leaf.get("name"))
                        leaf = leaf.get("name");
                    b.name = text(leaf);
                    if (simple(x)) {
                        b.id = nameOf(x);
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
        Name prefix;
    };
    void ignored(Decl &, Syntax, size_t, Use) {}
    void inBody(Decl &d, Syntax x, size_t split, Use use) {
        use.body = true;
        children(d, x, split, use);
    }
    void arguments(Decl &d, Syntax x, size_t split, Use use) {
        use.templ = true;
        use.pointer = false;
        children(d, x, split, use);
    }
    void qualified(Decl &d, Syntax x, size_t split, Use use) {
        auto scope = x.get("scope");
        if (scope) {
            references(d, scope, split, use);
            use.prefix = use.prefix.append(nameOf(scope));
        } else
            use.prefix.global = true;
        if (auto id = x.get("name"))
            references(d, id, split, use);
    }
    void identifier(Decl &d, Syntax x, size_t split, Use use) {
        auto parent = Syntax{ts_node_parent(x.n)};
        auto role = parent.get("declarator");
        if (role.begin() == x.begin() && role.end() == x.end())
            return;
        if (parent.get("name").begin() == x.begin() && (type_symbol(mapping(parent).kind)))
            return;
        auto id = text(x);
        bool scope = parent.kind() == Form::QualifiedIdentifier && parent.get("scope").begin() == x.begin();
        d.uses.push_back({use.prefix.child(id), x.begin() >= split, use.body,
                          use.pointer || parent.kind() == Form::Pointer, use.templ, use.smart, use.call,
                          scope});
    }
    void references(Decl &d, Syntax x, size_t split, Use use) {
        using Action = void (SubjectMapper::*)(Decl &, Syntax, size_t, Use);
        static const std::map<Form, Action> projection{
            {Form::Annotation, &SubjectMapper::ignored},
            {Form::AttributeDeclaration, &SubjectMapper::ignored},
            {Form::StringLiteral, &SubjectMapper::ignored},
            {Form::RawStringLiteral, &SubjectMapper::ignored},
            {Form::CompoundStatement, &SubjectMapper::inBody},
            {Form::InitializerList, &SubjectMapper::inBody},
            {Form::FieldInitializerList, &SubjectMapper::inBody},
            {Form::TemplateArgumentList, &SubjectMapper::arguments},
            {Form::QualifiedIdentifier, &SubjectMapper::qualified},
            {Form::Identifier, &SubjectMapper::identifier},
            {Form::TypeIdentifier, &SubjectMapper::identifier},
            {Form::NamespaceIdentifier, &SubjectMapper::identifier},
        };
        auto it = projection.find(x.kind());
        auto action = it == projection.end() ? &SubjectMapper::children : it->second;
        (this->*action)(d, x, split, std::move(use));
    }
    void children(Decl &d, Syntax x, size_t split, Use use) {
        auto typeNode = x.get("type");
        auto decl = x.get("declarator");
        if (decl.kind() == Form::InitDeclarator)
            decl = inner(decl);
        x.each([&](Syntax child) {
            auto sub = use;
            if (child.begin() == typeNode.begin()) {
                sub.pointer = decl.kind() == Form::Pointer || decl.kind() == Form::Ref ||
                              decl.kind() == Form::Group || inner(decl).kind() == Form::Group;
            }
            if (child.kind() == Form::TemplateArgumentList) {
                static const std::set<Strings> smart{
                    {"std", "shared_ptr"}, {"std", "weak_ptr"}, {"std", "unique_ptr"}};
                sub.smart = smart.contains(use.prefix.child(text(x.get("name"))).parts);
                sub.prefix = {};
            }
            if (x.kind() == Form::CallExpression && child.begin() == x.get("function").begin())
                sub.call = true;
            references(d, child, split, sub);
        });
    }
    void callable(Decl &d, Syntax n, const Shape &sh, const Name &path, Decl *owner) {
        auto fn = sh.fn, id = sh.id, body = n.get("body"), init = n.find(Form::FieldInitializerList);
        d.kind = owner ? Kind::Method : Kind::Function;
        if (id.kind() == Form::QualifiedIdentifier)
            fail(id, "write member definitions inside their Cova class");
        d.name = text(id);
        d.is_constructor = owner && d.name == owner->name;
        d.is_destructor = id.kind() == Form::DestructorName;
        d.is_pure_virtual |= atom(n.get("default_value")) == Atom::Zero;
        auto trailing = fn.find(Form::TrailingReturnType).child();
        if (trailing)
            type(d.type, trailing, Shape(trailing.get("declarator")));
        else
            type(d.type, n, sh);
        vector<Syntax> cuts;
        fn.get("parameters").each([&](Syntax param) {
            if (!param.get("declarator") && atom(param.get("type")) == Atom::Void)
                return;
            ParameterSpec v;
            Shape ps(param.get("declarator"));
            if (ps.id.kind() == Form::Identifier)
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
                               (!trailing && n.get("type").token() == Form::Auto) ||
                               id.kind() == Form::OperatorCast;
        if (!body && !(d.is_destructor && d.is_pure_virtual))
            return;
        if (body && in_header && !local) {
            d.body_offset = body.begin() - n.begin();
            return;
        }
        if (local)
            d.kind = Kind::Local;
        auto boundary = init ? init : body;
        if (body)
            d.header = range(n.begin(), boundary.begin()) + ";";
        auto cursor = n.begin();
        string prefix;
        n.each(
            [&](Syntax x) {
                if (owner && (x.kind() == Form::Virtual || x.kind() == Form::Explicit ||
                              (x.kind() == Form::Storage && x.token() == Form::Static))) {
                    prefix += range(cursor, x.begin());
                    cursor = x.end();
                }
            },
            true);
        prefix += range(cursor, id.begin());
        auto &def = d.definition;
        def.kind = Decl::Definition::Kind::callable;
        def.scope = (local ? path : d.ns.append(path)).key();
        def.result = prefix;
        def.trailing = !local && !prefix.empty() && n.get("type").token() != Form::Auto && !d.ns.empty();
        if (owner && d.ns.empty() && !trailing && simple(n.get("type")) && n.get("type").begin() >= cursor)
            def.nested_type = n.get("type").begin() - cursor;
        cursor = id.begin();
        for (auto cut : cuts) {
            auto keep = slice(cursor, cut.find(Form::Equals).begin());
            def.declarator += keep.substr(0, keep.find_last_not_of(" \t") + 1);
            cursor = cut.end();
        }
        fn.each([&](Syntax x) {
            if (x.kind() == Form::VirtualSpecifier) {
                def.declarator += slice(cursor, x.begin());
                cursor = x.end();
            }
        });
        def.declarator += slice(cursor, fn.end());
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
        d.kind = owner ? Kind::Field : Kind::Variable;
        auto bits = n.find(Form::BitfieldClause);
        if (bits) {
            d.bit_width = text(bits.child());
            if (!sh.id)
                d.kind = Kind::Padding;
        }
        if (owner)
            return;
        if (d.is_static) {
            d.kind = Kind::Local;
            d.definition.kind = Decl::Definition::Kind::internal;
        } else if (d.is_constexpr) {
            d.definition.kind = Decl::Definition::Kind::constant;
        } else if (!d.is_inline && n.find(Form::Storage).token() != Form::Extern) {
            if (n.get("type").token() == Form::Auto)
                fail(n, "global auto requires an inline definition");
            d.definition.kind = Decl::Definition::Kind::global;
            d.definition.declarator =
                range(n.begin(), x.kind() == Form::InitDeclarator ? inner(x).end() : x.end()) + ";";
            references(d, n, value.begin(), {});
        }
    }
    void ordinary(Decl &d, Syntax n, const Name &path, Decl *owner) {
        Shape sh(n.get("declarator"));
        if (n.get("declarator").kind() == Form::OperatorCast) {
            auto cast = n.get("declarator");
            d.kind = Kind::Method;
            d.name = range(cast.begin(), inner(cast).begin());
            specifiers(d, n, inner(cast));
            type(d.type, cast, Shape(Syntax{}));
            if (n.get("body"))
                d.body_offset = n.get("body").begin() - n.begin();
            return;
        }
        if (sh.grouped) {
            if (std::count_if(sh.chain.begin(), sh.chain.end(),
                              [](Syntax x) { return x.kind() == Form::Function; }) > 1)
                fail(n, "unsupported nested declarator");
            sh.fn = {};
        }
        specifiers(d, n, sh.fn);
        if (sh.fn)
            callable(d, n, sh, path, owner);
        else if (n.get("declarator") || n.find(Form::BitfieldClause))
            variable(d, n, sh, owner);
        else
            d.kind = Kind::Raw;
    }
    void import(Syntax n, const Name &ns, bool hidden) {
        auto &list = hidden ? unit.private_imports : unit.imports;
        list.push_back({ns, text(n), nameOf(n.child()), bool(n.find(Form::Namespace)), p.decls.size()});
    }
    void privateImports(Syntax body, const Name &ns) {
        body.each([&](Syntax x) {
            if (x.kind() == Form::UsingDeclaration)
                import(x, ns, true);
            if (x.kind() == Form::NamespaceDefinition)
                privateImports(x.get("body"), ns.append(nameOf(x.get("name"))));
        });
    }
    struct Frame {
        Name ns, path;
        Decl *owner;
        string access;
    };
    using Mapping = void (SubjectMapper::*)(Syntax, Frame &, Decl &);
    struct Binding {
        Kind kind;
        Mapping map;
    };
    void raw(Syntax, Frame &, Decl &) {}
    void accessLabel(Syntax n, Frame &f, Decl &) { f.access = text(n); }
    void hidden(Syntax n, Frame &f, Decl &d) {
        if (f.owner)
            fail(n, "visibility blocks require file or namespace scope");
        auto body = n.get("body");
        privateImports(body, f.ns);
        const auto content =
            n.kind() == Form::AnnotationBlock ? string(slice(body.begin() + 1, body.end() - 1)) : text(n);
        if (d.parent_block || !d.wrap.before.empty()) {
            d.kind = Kind::Local;
            d.header.clear();
            d.impl = content;
        } else {
            unit.implementation_preamble.push_back(namespace_block(f.ns, content));
        }
    }
    void space(Syntax n, Frame &f, Decl &d) {
        auto id = n.get("name");
        if (!id)
            return hidden(n, f, d);
        visit(n.get("body"), f.ns.append(nameOf(id)), {}, nullptr, d.parent_block);
    }
    void spaceAlias(Syntax n, Frame &f, Decl &) { unit.includes.push_back(namespace_block(f.ns, text(n))); }
    void directive(Syntax n, Frame &f, Decl &d) {
        if (!ctx.directives.contains(n.begin()))
            return;
        d.name = ctx.name(n.n);
        if (ctx.public_includes.contains(n.begin()) && !f.owner && f.ns.empty() && !unit.ordered) {
            unit.includes.push_back(d.header);
            return;
        }
        d.kind = Kind::Directive;
        unit.ordered = true;
    }
    void usingDecl(Syntax n, Frame &f, Decl &d) {
        if (f.owner || d.parent_block)
            return;
        import(n, f.ns, false);
        d.kind = Kind::Skip;
    }
    void alias(Syntax n, Frame &, Decl &d) {
        const bool usingForm = bool(n.get("name"));
        auto t = usingForm ? n.get("type") : n;
        d.name = usingForm ? text(n.get("name")) : text(Shape(n.get("declarator")).id);
        if (simple(t.get("type")) &&
            (!t.get("declarator") || t.get("declarator").kind() == Form::TypeIdentifier))
            d.alias_target = nameOf(t.get("type"));
    }
    void templateDecl(Syntax n, Frame &, Decl &d) {
        n.each([&](Syntax c) {
            if (c.get("name") && c.get("name").kind() != Form::TemplateType) {
                d.kind = Kind::TemplateType;
                d.name = text(c.get("name"));
            } else if (c.get("declarator"))
                d.name = text(Shape(c.get("declarator")).id);
        });
    }
    void nested(Syntax n, Decl &d) {
        auto id = nameOf(n.get("name"));
        for (auto &cls : p.decls) {
            if (cls.unit != uid || cls.ns != d.ns || cls.name != id.parts.front())
                continue;
            if (std::any_of(cls.members.begin(), cls.members.end(),
                            [&](const Decl &m) { return m.name == id.leaf(); }))
                continue;
            Decl forward;
            forward.kind = Kind::Forward;
            forward.name = id.leaf();
            forward.header = spelling(d.kind) + " " + forward.name + ";";
            forward.access = cls.kind == Kind::Class ? "private" : "public";
            forward.unit = uid;
            cls.members.insert(cls.members.begin(), std::move(forward));
        }
        d.kind = Kind::Nested;
        d.definition.kind = Decl::Definition::Kind::internal;
        d.name.clear();
    }
    void recordDecl(Syntax n, Frame &f, Decl &d) {
        auto body = n.get("body");
        d.name = text(n.get("name"));
        if (!body) {
            d.kind = Kind::Forward;
            return;
        }
        if (!f.owner && n.get("name").kind() == Form::QualifiedIdentifier)
            return nested(n, d);
        if (!record(d.kind))
            return;
        d.header = range(n.begin(), body.begin());
        bases(d, n.find(Form::BaseClassClause));
        visit(body, f.ns, f.path.child(d.name), &d);
    }
    void declarator(Syntax n, Frame &f, Decl &d) { ordinary(d, n, f.path, f.owner); }
    // Declaration nodes, output kinds and the fields to project are registered together.
    static Binding mapping(Syntax n) {
        static const std::map<Form, Binding> schema{
            {Form::AccessSpecifier, {Kind::Skip, &SubjectMapper::accessLabel}},
            {Form::AnnotationBlock, {Kind::Skip, &SubjectMapper::hidden}},
            {Form::NamespaceDefinition, {Kind::Skip, &SubjectMapper::space}},
            {Form::NamespaceAliasDefinition, {Kind::Skip, &SubjectMapper::spaceAlias}},
            {Form::Annotation, {Kind::Skip, &SubjectMapper::directive}},
            {Form::StructSpecifier, {Kind::Struct, &SubjectMapper::recordDecl}},
            {Form::ClassSpecifier, {Kind::Class, &SubjectMapper::recordDecl}},
            {Form::EnumSpecifier, {Kind::Enum, &SubjectMapper::recordDecl}},
            {Form::UsingDeclaration, {Kind::Using, &SubjectMapper::usingDecl}},
            {Form::AliasDeclaration, {Kind::Alias, &SubjectMapper::alias}},
            {Form::TypeDefinition, {Kind::Alias, &SubjectMapper::alias}},
            {Form::TemplateDeclaration, {Kind::Template, &SubjectMapper::templateDecl}},
            {Form::FriendDeclaration, {Kind::Friend, &SubjectMapper::raw}},
            {Form::FieldDeclaration, {Kind::Field, &SubjectMapper::declarator}},
            {Form::Declaration, {Kind::Variable, &SubjectMapper::declarator}},
            {Form::FunctionDefinition, {Kind::Function, &SubjectMapper::declarator}}};
        auto it = schema.find(n.kind());
        return it == schema.end() ? Binding{Kind::Raw, &SubjectMapper::raw} : it->second;
    }
    void visit(Syntax block, const Name &ns, const Name &path, Decl *owner,
               std::shared_ptr<const Subject> parent = {}) {
        Frame frame{ns, path, owner, owner && owner->kind == Kind::Class ? "private" : "public"};
        auto emit = [&](auto &&self, Syntax n) -> void {
            if (n.kind() == Form::AnnotationBlock && !ctx.implementation_scopes.contains(n.begin())) {
                auto scope = std::make_shared<Subject>();
                scope->kind = Kind::Block;
                scope->parent_block = parent;
                if (auto it = ctx.wraps.find(n.begin()); it != ctx.wraps.end()) scope->wrap = it->second;
                scope->unit = uid;
                scope->ns = ns;
                scope->source_begin = n.begin();
                scope->source_end = n.end();
                unit.ordered = true;
                parent = scope;
                auto &children = owner ? owner->members : p.decls;
                const auto first = children.size();
                n.get("body").each([&](Syntax child) { self(self, child); });
                if (first == children.size()) {
                    Subject anchor;
                    anchor.kind = Kind::Block;
                    anchor.unit = uid;
                    anchor.access = frame.access;
                    anchor.parent_block = parent;
                    children.push_back(std::move(anchor));
                }
                parent = scope->parent_block;
                return;
            }
            auto binding = mapping(n);
            auto t = n.get("type");
            if (binding.kind == Kind::Field && !n.get("declarator") && type_symbol(mapping(t).kind)) {
                n = t;
                binding = mapping(n);
            }
            Decl d;
            d.kind = binding.kind;
            d.unit = uid;
            d.source_file_id = buffer;
            d.file = ctx.syntax.file;
            d.ns = ns;
            d.access = frame.access;
            d.source_begin = n.begin() - offset;
            auto end = n.next().kind() == Form::Semi ? n.next().end() : n.end();
            d.source_end = end - offset;
            d.line = int(ts_node_start_point(n.n).row) + 1 - (offset ? 1 : 0);
            d.header = range(n.begin(), end);
            d.parent_block = parent;
            if (auto wrap = ctx.wraps.find(n.begin()); wrap != ctx.wraps.end()) {
                d.wrap = wrap->second;
                if (d.wrap.joins_next || ctx.ordered_snapshot) unit.ordered = true;
            }
            auto attributes = attached.extract(n.begin());
            if (attributes)
                for (auto tag : attributes.mapped()) {
                    d.source_begin = std::min(d.source_begin, size_t(ts_node_start_byte(tag)) - offset);
                    d.attrs.push_back(metadata(ctx.syntax, tag, ctx.name(tag)));
                }
            (this->*binding.map)(n, frame, d);
            if (d.kind == Kind::Skip)
                return;
            if (record(d.kind)) {
                auto body = n.get("body");
                n.each([&](Syntax c) {
                    if (c.begin() != body.begin())
                        references(d, c, string::npos, {});
                });
            } else if (d.uses.empty())
                references(d, n, string::npos, {});
            (owner ? owner->members : p.decls).push_back(std::move(d));
        };
        block.each([&](Syntax n) { emit(emit, n); });
    }
};
struct SourceState {
    Context &context;
    Project &project;
    size_t unit, first, offset;
    const string &source;
    const string &file;
    Input input;
    const Name &ns;
    const string &owner;
};
void materialize(SourceState &state) {
    auto &[c, p, unit, first, offset, source, file, input, ns, owner] = state;
    const auto buffer = p.sources.size();
    p.sources.push_back(source);
    SubjectMapper lower{c, p, unit, buffer, offset, input, c.apply(), p.units[unit], {}};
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
        lower.visit(root, ns, {}, nullptr);
    else {
        auto &cls = p.decls.at(p.named.at(owner));
        lower.visit(root.child().get("body"), cls.ns, Name{}.child(cls.name), &cls);
    }
    if (!lower.attached.empty())
        error(file, "unsupported annotation target");
}

constexpr Processor<SourceState> source_steps[] = {
    {"collect CST subjects", [](SourceState &s) { s.context.collect(s.context.syntax.root()); }},
    {"bind annotations",
     [](SourceState &s) {
         expand(s.context, s.input == Input::business && s.project.deferred
                               ? &s.project.syntax_snapshots.emplace_back()
                               : nullptr);
     }},
    {"map subjects", materialize},
    {"index declarations", [](SourceState &s) {
         if (s.context.ordered_snapshot)
             s.project.units[s.unit].ordered = true;
         s.project.index_types(s.first);
     }}};
} // namespace
void finish_syntax(Project &p, vector<vector<Patch>> &groups) {
    auto builtins = std::move(groups.front());
    groups.erase(groups.begin());
    vector<vector<Patch>> edits(p.trees.size());
    auto accept = [&](const Patch &patch) {
        auto file = std::stoul(patch.owner);
        edits.at(file).push_back(patch);
    };
    for (auto &patch : builtins)
        accept(patch);
    for (auto &group : groups)
        std::erase_if(group, [&](const Patch &patch) {
            if (string("HPABE").find(patch.kind) == string::npos)
                return false;
            accept(patch);
            return true;
        });
    if (std::any_of(edits.begin(), edits.end(), [](auto &items) { return !items.empty(); })) {
        p.decls.clear();
        p.named.clear();
        p.namespaces.clear();
        p.sources.clear();
        for (size_t i = 0; i < p.trees.size(); ++i) {
            auto &c = *p.trees[i];
            c.edits.clear();
            for (auto &patch : edits[i]) {
                auto offset = std::stoul(patch.owner.substr(patch.owner.find(':') + 1));
                apply_patch(c, uint32_t(offset), patch);
            }
            bind_wraps(c);
            for (auto tag : c.tags)
                if (!c.directives.contains(ts_node_start_byte(tag)))
                    c.replace(tag, "");
            p.units[i] = Unit{p.units[i].rel, {}, {}};
            Name ns;
            string owner;
            SourceState state{c,  p,    i, p.decls.size(), 0, c.syntax.source, c.syntax.file, Input::business,
                              ns, owner};
            materialize(state);
            p.index_types(state.first);
        }
        p.resolve_types();
    }
    p.trees.clear();
    p.syntax_snapshots.clear();
}
void parse_source(Project &p, size_t unit, const string &source, const string &file, Input input, Name ns,
                  const string &owner) {
    // Parse generated members in class context, including access labels and constructors.
    const string prefix = owner.empty() ? "" : "struct CovaGenerated {\n";
    const string wrapped = owner.empty() ? "" : prefix + source + "\n};";
    auto tree = std::make_shared<Context>(owner.empty() ? source : wrapped, file);
    if (input == Input::business && p.deferred)
        p.trees.push_back(tree);
    auto &c = *tree;
    SourceState state{c, p, unit, p.decls.size(), prefix.size(), source, file, input, ns, owner};
    run_pipeline(state, source_steps);
}
} // namespace covac

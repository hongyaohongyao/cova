#pragma once
#include "SourceView.hpp"

namespace covac::syntax {
struct TypeReader : SourceView {
    void type(TypeSpec &t, Syntax n, const Shape &shape) {
        auto base = n.get("type");
        if (!base)
            return;
        t.name = text(base);
        if (simple(base))
            t.id = nameOf(base);
        size_t start = base.begin(), end = base.end();
        static const std::map<Form, bool cova::PointerQualifier::*> qualifiers{
            {Form::Const, &cova::PointerQualifier::isConst}, {Form::Volatile, &cova::PointerQualifier::isVolatile}};
        auto cv = [&](Syntax x, cova::PointerQualifier &c) {
            if (auto it = qualifiers.find(x.token()); it != qualifiers.end()) {
                c.*(it->second) = true;
                start = std::min(start, x.begin());
                end = std::max(end, x.end());
            }
        };
        n.each([&](Syntax x) {
            if (x.kind() == Form::Qualifier)
                cv(x, t);
        });
        struct Modifier {
            TypeSpec &t;
            size_t &end;
            const TypeReader &mapper;
            decltype(cv) &qualify;
            void boundary(Syntax x) const {
                auto sub = inner(x);
                end = sub ? sub.begin() : x.end();
            }
            void array(Syntax x) const {
                t.arrayDimensions.insert(t.arrayDimensions.begin(), mapper.text(x.get("size")));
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
                t.isRValueReference = bool(x.find(Form::DoubleAmp));
                t.isLValueReference = !t.isRValueReference;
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
            t.isPartial = true;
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
        for (auto &dim : t.arrayDimensions)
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
        static const std::map<Form, SourceRange Decl::*> expressions{{Form::Explicit, &Decl::explicit_expression},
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
                        b.isPartial = true;
                    d.bases.push_back(b);
                    b = {};
                }
            },
            true);
    }
};
} // namespace covac::syntax

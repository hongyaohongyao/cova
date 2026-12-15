#pragma once
#include "Types.hpp"
#include "References.hpp"
#include "split/Placement.hpp"

namespace covac::syntax {
struct Declarations : TypeReader {
    Kind (*declaration_kind)(Syntax);
    void references(Decl &d, Syntax n, size_t split, ReferenceScanner::Use use) const {
        ReferenceScanner{static_cast<const SourceView &>(*this), declaration_kind}.references(d, n, split, use);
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
        const auto placement = place_function(d, owner != nullptr, bool(body),
            !trailing && n.get("type").token() == Form::Auto, id.kind() == Form::OperatorCast);
        if (placement == FunctionPlacement::Declaration) return;
        if (placement == FunctionPlacement::HeaderBody) {
            d.body_offset = body.begin() - n.begin();
            return;
        }
        const bool local = placement == FunctionPlacement::Local;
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
        using Placement = Decl::Definition::Kind;
        d.definition.kind = place_variable(d, n.find(Form::Storage).token() == Form::Extern);
        if (d.definition.kind == Placement::internal)
            d.kind = Kind::Local;
        if (d.definition.kind == Placement::global) {
            if (n.get("type").token() == Form::Auto)
                fail(n, "global auto requires an inline definition");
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
};
} // namespace covac::syntax

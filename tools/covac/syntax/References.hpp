#pragma once
#include "SourceView.hpp"

namespace covac::syntax {
struct ReferenceScanner : SourceView {
    Kind (*declaration_kind)(Syntax);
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
        if (parent.get("name").begin() == x.begin() && (type_symbol(declaration_kind(parent))))
            return;
        auto id = text(x);
        bool scope = parent.kind() == Form::QualifiedIdentifier && parent.get("scope").begin() == x.begin();
        d.uses.push_back({use.prefix.child(id), x.begin() >= split, use.body,
                          use.pointer || parent.kind() == Form::Pointer, use.templ, use.smart, use.call,
                          scope});
    }
    void references(Decl &d, Syntax x, size_t split, Use use) {
        using Action = void (ReferenceScanner::*)(Decl &, Syntax, size_t, Use);
        static const std::map<Form, Action> projection{
            {Form::Annotation, &ReferenceScanner::ignored},
            {Form::AttributeDeclaration, &ReferenceScanner::ignored},
            {Form::StringLiteral, &ReferenceScanner::ignored},
            {Form::RawStringLiteral, &ReferenceScanner::ignored},
            {Form::CompoundStatement, &ReferenceScanner::inBody},
            {Form::InitializerList, &ReferenceScanner::inBody},
            {Form::FieldInitializerList, &ReferenceScanner::inBody},
            {Form::TemplateArgumentList, &ReferenceScanner::arguments},
            {Form::QualifiedIdentifier, &ReferenceScanner::qualified},
            {Form::Identifier, &ReferenceScanner::identifier},
            {Form::TypeIdentifier, &ReferenceScanner::identifier},
            {Form::NamespaceIdentifier, &ReferenceScanner::identifier},
        };
        auto it = projection.find(x.kind());
        auto action = it == projection.end() ? &ReferenceScanner::children : it->second;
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
};
} // namespace covac::syntax

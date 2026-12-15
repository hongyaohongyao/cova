#pragma once
#include "Node.hpp"

namespace covac::syntax {
struct SourceView {
    const SourceContext &ctx;
    const string &code;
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
};
} // namespace covac::syntax

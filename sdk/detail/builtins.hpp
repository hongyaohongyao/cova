#pragma once
#include "../annotation.hpp"
#include <set>

namespace cova {
namespace detail {
struct IncludeProcessor final : Processor {
    void process(Context &ctx) override {
        for (auto tag : ctx.annotations("include")) {
            auto args = tag.arguments();
            if (args.size() != 1)
                ctx.error(tag, "expected #include(\"path\")");
            auto literal = args.front();
            auto contents = literal.children(true);
            if (literal.type() != "string_literal" || contents.size() != 1 ||
                contents.front().type() != "string_content" || literal.firstChild().type() != "\"")
                ctx.error(tag, "expected a plain include path");
            ctx.addInclude(tag, contents.front().text());
        }
    }
};
struct PrivateScopeProcessor final : Processor {
    void process(Context &ctx) override {
        for (auto tag : ctx.annotations("private_scope"))
            if (tag.parent().type() != "annotation_block" || tag.field("arguments"))
                ctx.error(tag, "expected #private_scope { ... }");
    }
};
struct PackProcessor final : Processor {
    void process(Context &ctx) override {
        const std::set<std::string> sizes = {"1", "2", "4", "8", "16"};
        for (auto tag : ctx.annotations("Pack")) {
            auto args = tag.arguments();
            if (args.size() != 1 || !sizes.count(args.front().text()))
                ctx.error(tag, "#Pack requires a power of two from 1 to 16");
            auto t = tag.subject();
            if (!t)
                ctx.error(tag, "annotation needs a subject");
            if (t.type() != "class_specifier" && t.type() != "struct_specifier")
                ctx.error(tag, "#Pack requires a record");
            ctx.wrap(tag, "#pragma pack(push, " + args.front().text() + ")", "#pragma pack(pop)");
        }
    }
};
struct DirectiveProcessor final : Processor {
    enum Position { open, alternate, fallback, close, forbidden };
    static const std::map<std::string, Position> &positions() {
        static const std::map<std::string, Position> table = {
            {"if", open},          {"ifdef", open},      {"ifndef", open},       {"elif", alternate},
            {"else", fallback},    {"endif", close},     {"define", forbidden},  {"undef", forbidden},
            {"pragma", forbidden}, {"error", forbidden}, {"warning", forbidden}, {"line", forbidden}};
        return table;
    }
    void process(Context &ctx) override {
        struct Branch {
            CstNode tag;
            bool ended;
        };
        std::vector<Branch> stack;
        for (auto tag : ctx.annotations()) {
            auto name = tag.field("name").text();
            auto rule = positions().find(name);
            if (rule == positions().end())
                continue;
            auto pos = rule->second;
            if (pos == forbidden)
                ctx.error(tag, "unsupported directive #" + name);
            bool empty = pos == fallback || pos == close;
            auto args = tag.arguments();
            if (!tag.field("arguments") || args.size() != (empty ? 0u : 1u))
                ctx.error(tag, "wrong arguments for #" + name);
            auto value = empty ? std::string() : args.front().text();
            if (value.find_first_of("\r\n") != std::string::npos)
                ctx.error(tag, "expected a single line condition");
            if (pos == open)
                stack.push_back({tag, false});
            else if (stack.empty() || stack.back().tag.parent() != tag.parent())
                ctx.error(tag, "unmatched conditional directive");
            else if (pos == close)
                stack.pop_back();
            else if (stack.back().ended)
                ctx.error(tag, "conditional branch after #else()");
            else
                stack.back().ended = pos == fallback;
            ctx.directive(tag, "#" + name + (empty ? "" : " " + value));
        }
        if (!stack.empty())
            ctx.error(stack.back().tag, "unclosed conditional directive");
    }
};
inline bool syntaxAnnotation(const std::string &name) {
    static const std::set<std::string> names = {"include", "Pack", "private_scope"};
    return names.count(name) || DirectiveProcessor::positions().count(name);
}
inline void invokeBuiltins(Context &ctx) {
    invokeProcessor<IncludeProcessor>(ctx);
    invokeProcessor<PrivateScopeProcessor>(ctx);
    invokeProcessor<PackProcessor>(ctx);
    invokeProcessor<DirectiveProcessor>(ctx);
}
} // namespace detail
} // namespace cova

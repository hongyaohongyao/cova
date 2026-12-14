#pragma once
#include "../annotation.hpp"
#include <set>

namespace cova {
namespace detail {
struct IncludeProcessor final : Processor<IncludeProcessor> {
    static AnnotationRole covaAnnotationRole(const std::string &name) {
        return name == "include" ? AnnotationRole::Syntax : AnnotationRole::Attribute;
    }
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
struct PrivateScopeProcessor final : Processor<PrivateScopeProcessor> {
    static AnnotationRole covaAnnotationRole(const std::string &name) {
        return name == "private_scope" ? AnnotationRole::Implementation : AnnotationRole::Attribute;
    }
    void process(Context &ctx) override {
        for (auto tag : ctx.annotations("private_scope"))
            if (tag.parent().type() != "annotation_block" || !tag.arguments().empty())
                ctx.error(tag, "expected #private_scope { ... }");
    }
};
struct PackProcessor final : Processor<PackProcessor> {
    static AnnotationRole covaAnnotationRole(const std::string &name) {
        return name == "Pack" ? AnnotationRole::Syntax : AnnotationRole::Attribute;
    }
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
struct MacroProcessor final : Processor<MacroProcessor> {
    static AnnotationRole covaAnnotationRole(const std::string &name) {
        return supports(name) ? AnnotationRole::Syntax : AnnotationRole::Attribute;
    }
    static bool supports(const std::string &name) {
        return name == "define" || name == "undef";
    }
    static void validate(Context &ctx, CstNode node, const std::set<std::string> &parameters) {
        if (node.type() == "annotation_operand" && !parameters.count(node.field("parameter").text()))
            ctx.error(node, "expected a declared macro parameter after #");
        for (auto child : node.children(true))
            validate(ctx, child, parameters);
    }
    void process(Context &ctx) override {
        static const std::set<std::string> values = {
            "identifier", "number_literal", "string_literal", "char_literal", "true", "false", "null", "annotation_tokens"
        };
        for (auto tag : ctx.annotations()) {
            const auto name = tag.field("name").text();
            const auto args = tag.arguments();
            if (!supports(name)) {
                for (auto arg : args) validate(ctx, arg, {});
                continue;
            }
            auto subject = tag.subject();
            if ((name == "define" && (!subject || (subject.type() != "annotation_block" &&
                    subject.type() != "class_specifier" && subject.type() != "struct_specifier"))) ||
                (name == "undef" && tag.parent().type() == "annotation_block") || args.empty() ||
                args.size() > (name == "define" ? 2u : 1u))
                ctx.error(tag, "expected #define(NAME[, value]) {...} or #undef(NAME)");
            const auto head = args.front();
            const bool function = head.type() == "call_expression";
            const auto id = function ? head.field("function") : head;
            if (!id || id.type() != "identifier" || (function && (name != "define" || args.size() != 2)))
                ctx.error(tag, "expected a macro name or a function macro with a replacement");
            std::string code = "#" + name + " " + id.text();
            std::set<std::string> parameters;
            if (function) {
                code += "(";
                for (auto param : head.arguments()) {
                    if (param.type() != "identifier" || !parameters.insert(param.text()).second)
                        ctx.error(tag, "expected distinct macro parameter names");
                    if (parameters.size() > 1) code += ", ";
                    code += param.text();
                }
                code += ")";
            }
            if (args.size() == 2) {
                if (!function && !values.count(args.back().type()))
                    ctx.error(tag, "expected a literal or identifier as macro value");
                validate(ctx, args.back(), parameters);
                code += " " + args.back().text();
            }
            if (code.find_first_of("\r\n") != std::string::npos)
                ctx.error(tag, "expected a single line macro");
            if (name == "define")
                ctx.wrap(tag, code, "#undef " + id.text());
            else
                ctx.directive(tag, "\n" + code + "\n");
        }
    }
};
struct DirectiveProcessor final : Processor<DirectiveProcessor> {
    static AnnotationRole covaAnnotationRole(const std::string &name) {
        return positions().count(name) ? AnnotationRole::Alternatives : AnnotationRole::Attribute;
    }
    enum Position { open, alternate, fallback, forbidden };
    static const std::map<std::string, Position> &positions() {
        static const std::map<std::string, Position> table = {
            {"if", open},          {"ifdef", open},      {"ifndef", open},       {"elif", alternate},
            {"else", fallback},    {"endif", forbidden},
            {"pragma", forbidden}, {"error", forbidden}, {"warning", forbidden}, {"line", forbidden}};
        return table;
    }
    void process(Context &ctx) override {
        std::vector<CstNode> continuations;
        for (auto tag : ctx.annotations()) {
            auto name = tag.field("name").text();
            auto rule = positions().find(name);
            if (rule == positions().end())
                continue;
            auto pos = rule->second;
            if (pos == forbidden)
                ctx.error(tag, "unsupported directive #" + name);
            auto args = tag.arguments();
            if (args.size() != (pos == fallback ? 0u : 1u))
                ctx.error(tag, "wrong arguments for #" + name);
            auto block = tag.subject();
            if (!block || (block.type() != "annotation_block" && block.type() != "class_specifier" &&
                           block.type() != "struct_specifier"))
                ctx.error(tag, "expected #" + name + " block");
            if (pos != open && std::find(continuations.begin(), continuations.end(), tag) == continuations.end())
                ctx.error(tag, "unmatched conditional directive");
            auto next = block.nextSibling();
            while (next && (next.extra() || next.type() == ";")) next = next.nextSibling();
            bool last = true;
            if (pos != fallback && next && (next.type() == "annotation_block" || next.type() == "annotation")) {
                auto candidate = next.type() == "annotation" ? next : next.field("annotation");
                auto it = positions().find(candidate.field("name").text());
                if (it != positions().end() && (it->second == alternate || it->second == fallback)) {
                    continuations.push_back(candidate);
                    last = false;
                }
            }
            auto value = args.empty() ? std::string() : args.front().text();
            if (value.find_first_of("\r\n") != std::string::npos)
                ctx.error(tag, "expected a single line condition");
            ctx.wrap(tag, "#" + name + (value.empty() ? "" : " " + value), last ? "#endif" : "", !last);
        }
    }
};
} // namespace detail
} // namespace cova

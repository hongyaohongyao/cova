#pragma once
#include "../annotation.hpp"

namespace cova {
namespace detail {
struct MacroProcessor final : Processor<MacroProcessor> {
    static AnnotationRole covaAnnotationRole(const std::string &name) {
        if (name == "undef") return AnnotationRole::Standalone;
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
            if ((name == "define" && !tag.subject()) ||
                (name == "undef" && tag.parent().type() == "annotation_block") || args.empty() ||
                args.size() > (name == "define" ? 2u : 1u))
                ctx.error(tag, "expected #define(NAME[, value]) before a subject or block, or #undef(NAME)");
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
            if (name == "define") {
                const auto macro = "(\"" + id.text() + "\")";
                ctx.wrap(tag, "#pragma push_macro" + macro + "\n#undef " + id.text() + "\n" + code,
                         "#pragma pop_macro" + macro);
            } else
                ctx.directive(tag, "\n" + code + "\n");
        }
    }
};
} // namespace detail
} // namespace cova

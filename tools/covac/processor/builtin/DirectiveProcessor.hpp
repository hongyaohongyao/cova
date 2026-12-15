#pragma once
#include "../annotation.hpp"

namespace cova {
namespace detail {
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

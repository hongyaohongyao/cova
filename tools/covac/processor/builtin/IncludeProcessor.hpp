#pragma once
#include "../annotation.hpp"

namespace cova {
namespace detail {
struct IncludeProcessor final : Processor<IncludeProcessor> {
    static AnnotationRole covaAnnotationRole(const std::string &name) {
        return name == "include" ? AnnotationRole::Standalone : AnnotationRole::Attribute;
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
} // namespace detail
} // namespace cova

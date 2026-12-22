#pragma once
#include "../annotation.hpp"

namespace cova {
namespace detail {
struct PrivateScopeProcessor final : Processor<PrivateScopeProcessor> {
    static AnnotationRole covaAnnotationRole(const std::string &name) {
        return name == "private_scope" ? AnnotationRole::Implementation : AnnotationRole::Attribute;
    }
    void process(Context &ctx) override {
        for (auto tag : ctx.annotations("private_scope"))
            if (!tag.subject() || !tag.arguments().empty())
                ctx.error(tag, "expected #private_scope before a declaration or block");
    }
};
} // namespace detail
} // namespace cova

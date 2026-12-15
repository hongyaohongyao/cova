#pragma once
#include "../annotation.hpp"

namespace cova {
namespace detail {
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
} // namespace detail
} // namespace cova

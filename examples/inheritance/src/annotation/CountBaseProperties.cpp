#include <annotation.hpp>
#include <string>

struct CountBasePropertiesProcessor : cova::Processor {
    void process(cova::Context& ctx) override {
        for (const auto& cls : ctx.classes("CountBaseProperties")) {
            int count = 0;
            for (const auto& base : cls.bases) {
                if (!base.declaration) continue;
                for (const auto& field : base.declaration->fields) {
                    if (field.has("Property")) ++count;
                }
            }
            ctx.addMember(cls.qualified, "public: static int basePropertyCount() { return "
                + std::to_string(count) + "; }");
        }
    }
};

COVA_PROCESSOR(CountBasePropertiesProcessor)

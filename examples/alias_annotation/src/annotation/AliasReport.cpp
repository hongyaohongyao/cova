#include <annotation.hpp>
#include <string>

struct AliasReportProcessor : cova::Processor {
    void process(cova::Context& ctx) override {
        int count = 0;
        for (const auto& cls : ctx.classes("Serializable")) {
            if (cls.kind != cova::ClassKind::Alias)
                ctx.error("expected a type alias: " + cls.qualified);
            if (cls.fields.size() || cls.methods.size() || cls.bases.size())
                ctx.error("aliases must have independent metadata");
            ++count;
        }
        if (ctx.findClass("game::Player")->has("Serializable"))
            ctx.error("alias marker leaked to the original class");
        const auto* fn = ctx.findClass("game::AttackFn");
        if (!fn || !fn->has("Callback")) ctx.error("missing Callback alias");
        ctx.addUnit("game/AliasReport", "namespace game { int aliasReport() { return "
            + std::to_string(count) + "; } }");
    }
};

COVA_PROCESSOR(AliasReportProcessor)

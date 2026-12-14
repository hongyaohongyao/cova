#include <annotation.hpp>

struct GodotClassProcessor : cova::Processor {
    void process(cova::Context& ctx) override {
        for (const auto& cls : ctx.classes("GodotClass")) {
            if (cls.bases.size() != 1)
                ctx.error(cls.qualified + " needs one direct base");
            ctx.insertCpp(cls.bodyStart(), "GDCLASS(" + cls.name + ", " +
                                           cls.bases.front().spelling + ")");
            std::string body = "protected: static void _bind_methods() {";
            for (const auto& method : cls.methods) {
                if (method.has("Bind"))
                    body += "godot::ClassDB::bind_method(godot::D_METHOD(\"" + method.name +
                            "\"), &" + cls.name + "::" + method.name + ");";
            }
            ctx.addMember(cls.qualified, body + "}");
        }
    }
};

COVA_PROCESSOR(GodotClassProcessor)

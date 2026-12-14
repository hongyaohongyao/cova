#include <annotation.hpp>
#include <string>

// Built for the host. The field's owner is qualified, e.g. game::Player.
struct GetterProcessor : cova::Processor {
    void process(cova::Context& ctx) override {
        for (const auto& field : ctx.fields("Getter")) {
            for (const cova::Annotation& getter : field.annotations("Getter")) {
                ctx.addMember(field.owner,
                    "public:\n"
                    "    " + field.type.spelling + " " + getter.get<std::string>(0) + "() const {\n"
                    "        return this->" + field.name + ";\n"
                    "    }\n");
            }
        }
    }
};

COVA_PROCESSOR(GetterProcessor)

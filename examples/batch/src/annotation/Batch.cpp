#include <annotation.hpp>
#include <algorithm>
#include <map>
#include <string>
#include <tuple>
#include <vector>

struct GenerateUpdate : cova::Processor {
    void process(cova::Context& ctx) override {
        std::map<std::string, std::string> objects;
        std::vector<std::tuple<int, std::string, std::string>> calls;

        for (const auto& cls : ctx.classes("Component")) {
            if (cls.annotation("Component").get<std::string>(0) != "frame") continue;
            for (const auto& method : cls.methods) {
                const auto* update = method.find("Update");
                if (!update || method.has("Ignore")) continue;
                if (method.access != "public")
                    ctx.error(cls.name + "::" + method.name + " must be public");
                objects.emplace(cls.qualified, std::string{});
                calls.emplace_back(update->get<int>("order", 0), cls.qualified, method.name);
            }
        }

        // Stable parameter order even if an update's order changes.
        std::string params = "std::string& trace";
        int i = 0;
        for (auto& object : objects) {
            object.second = "c" + std::to_string(i++);
            params += ", " + object.first + "& " + object.second;
        }

        // Break ties by fully qualified class name, then method name.
        std::sort(calls.begin(), calls.end());
        std::string code = "#include(\"string\")\nnamespace game {\n"
                           "void batchUpdate(" + params + ") {\n";
        for (const auto& call : calls)
            code += "    " + objects.at(std::get<1>(call)) + "." + std::get<2>(call) + "(trace);\n";
        code += "}\n}\n";
        ctx.addUnit("game/BatchUpdate", code);
    }
};

struct GenerateCount : cova::Processor {
    void process(cova::Context& ctx) override {
        int count = 0;
        for (const auto& cls : ctx.classes("Component")) {
            if (cls.annotation("Component").get<std::string>(0) != "frame") continue;
            for (const auto& method : cls.methods) {
                if (!method.has("Update") || method.has("Ignore")) continue;
                if (method.access != "public")
                    ctx.error(cls.name + "::" + method.name + " must be public");
                ++count;
            }
        }
        ctx.addUnit("game/Count", "namespace game { int updateCount() { return "
                    + std::to_string(count) + "; } }");
    }
};

COVA_PROCESSOR(GenerateUpdate)
COVA_PROCESSOR(GenerateCount)

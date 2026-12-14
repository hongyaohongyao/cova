#include <annotation.hpp>
#include <algorithm>
#include <string>
#include <utility>
#include <vector>

struct Updates : cova::Processor {
    void process(cova::Context& ctx) override {
        for (const auto& cls : ctx.classes("AutoUpdate")) {
            using Step = std::pair<int, std::string>;
            std::vector<Step> steps;
            for (const auto& method : cls.methods) {
                if (const cova::Annotation* tag = method.find("Update"))
                    steps.emplace_back(tag->get<int>("order", 0), method.name);
            }
            std::stable_sort(steps.begin(), steps.end(),
                [](const Step& a, const Step& b) { return a.first < b.first; });

            std::string code = "public: void runUpdates() {\n";
            for (const auto& step : steps) code += "    this->" + step.second + "();\n";
            ctx.addMember(cls.qualified, code + "}");
        }
    }
};

COVA_PROCESSOR(Updates)

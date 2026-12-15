#pragma once
#include "../annotation.hpp"
#include <fstream>

namespace cova { namespace driver {
inline void covac_write(const cova::Context& ctx, std::ostream& output) {
    output << ctx.patches().size() << '\n';
    for (const auto& patch : ctx.patches()) {
        const auto kind = patch.kind;
        const auto& owner = patch.target;
        const auto& code = patch.code;
        output << kind << ' ' << owner.size() << ' ' << code.size() << '\n';
        output << owner << code;
    }
}


template<size_t N, class Init>
int run(int argc, char** argv, const char* const (&sources)[N], Init init) {
    if (argc != 2) return 2;
    const char* current = "starting processor runner";
    try {
        std::ofstream output;
        output.exceptions(std::ios::badbit | std::ios::failbit);
        output.open(argv[1], std::ios::binary);
        cova::Snapshot project;
        init(project, current);
        const auto entries = cova::detail::processorList();
        output << entries.size() << '\n';
        for (const auto& entry : entries) {
            if (entry.source >= N)
                throw std::runtime_error("invalid processor source");
            current = sources[entry.source];
            cova::Context ctx(current, project);
            entry.invoke(ctx);
            output << entry.source << '\n';
            covac_write(ctx, output);
        }
        output.close();
    } catch (const std::exception& e) {
        std::cerr << current << ": " << e.what() << '\n';
        return 1;
    } catch (...) {
        std::cerr << current << ": non-standard exception\n";
        return 1;
    }
    return 0;
}
} } // namespace cova::driver

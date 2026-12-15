#include "Compiler.hpp"
#include "dependency/Plan.hpp"
#include "emit/Emitter.hpp"

namespace covac {

void compile_project(Compilation c) {
    auto &project = c.program;
    // Processors inspect resolved types before adding declarations.
    if (project.deferred) project.resolve_types();
    annotate(project, c.options);
    project.resolve_types();
    split_definitions(project);
    const auto plan = plan_dependencies(project);
    const auto files = render_project(project, plan, c.options.fixed_cpp_outputs);
    write_outputs(project, c.options, files);
}
} // namespace covac

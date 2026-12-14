#include "pipeline.hpp"

namespace covac {
namespace {
void host_layout(Compilation &c) {
    split_definitions(c.host);
}
void resolve(Compilation &c) {
    c.program.resolve_types();
}
void expand_annotations(Compilation &c) {
    annotate(c.program, c.host, c.options);
}
void split(Compilation &c) {
    split_definitions(c.program);
}
constexpr Processor<Compilation> phases[] = {
    {"host definitions", host_layout},        {"snapshot type resolution", resolve},
    {"built-in and user processors", expand_annotations}, {"final type resolution", resolve},
    {"definition splitting", split},          {"output planning", emit_project},
};
} // namespace
void compile_project(Compilation c) {
    run_pipeline(c, phases);
}
} // namespace covac

#pragma once
#include "project.hpp"

namespace covac {
// Static schedules. Input and output types are checked by the compiler.
// No processor needs to know its successor or to re-enter the parser.
template <class State> struct Processor {
    const char *name;
    void (*process)(State &);
};
template <class State, size_t N> void run_pipeline(State &state, const Processor<State> (&steps)[N]) {
    for (const auto &step : steps)
        step.process(state);
}
struct Compilation {
    Project &program;
    Project &host;
    const Options &options;
};
void compile_project(Compilation);
void emit_project(Compilation &);
} // namespace covac

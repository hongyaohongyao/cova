#pragma once
#include "model/Project.hpp"
#include "processor/host/Bridge.hpp"

namespace covac {
struct Options {
    fs::path root, out, sdk;
    vector<fs::path> includes, annotation_includes;
    string host = "c++", host_std = "14";
    bool fixed_cpp_outputs = false;
    bool allow_annotations = false, processor_bundles = false, named_bundle = false;
    fs::path processor_root;
    vector<fs::path> processors;
};
string read_file(const fs::path &);
void parse_source(Project &, size_t, const string &, const string &, Input, Name ns = {},
                  const string &owner = "");
using SyntaxEdits = std::map<size_t, vector<Patch>>;
void apply_syntax_edits(Project &, const SyntaxEdits &);
void annotate(Project &, const Options &);
void split_definitions(Project &);


struct Compilation {
    Project &program;
    const Options &options;
};
void compile_project(Compilation);
} // namespace covac

#pragma once
#include "model/Project.hpp"

namespace covac {
using Set = std::set<string>;
struct Needs {
    Set full, fwd, optional;
    std::set<size_t> functions;
    void add(const string &k, bool strong) {
        if (strong) {
            full.insert(k);
            fwd.erase(k);
        } else if (!full.count(k))
            fwd.insert(k);
    }
};
// A type DAG can remain acyclic even when two files need each other.
struct UnitPlan {
    Needs pub, cpp, hidden;
    bool ordered = false;
    std::set<size_t> types, variables;
    vector<size_t> order;
    vector<size_t> inline_imports;
    vector<size_t> header_imports;
};

struct DependencyPlan {
    vector<UnitPlan> plans;
    std::map<string, Needs> graph;
    std::map<string, size_t> symbols;
    vector<vector<size_t>> by_unit;
};
DependencyPlan plan_dependencies(const Project &);
} // namespace covac

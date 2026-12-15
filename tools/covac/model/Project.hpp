#pragma once
#include <deque>
#include "model/SourceFile.hpp"
#include "processor/detail/cst.hpp"

namespace covac {
namespace cst { class SourceContext; }
struct Project {
    bool deferred = false;
    vector<std::shared_ptr<cst::SourceContext>> trees;
    vector<Unit> units;
    vector<Decl> decls;
    vector<cova::detail::SyntaxTree> syntax_snapshots;
    std::deque<SourceDocument> sources;            // Original and generated Cova input buffers.
    std::map<string, Strings> bundles; // CMake entry -> virtual unit stems
    std::map<string, size_t> named;    // Cova-managed types only
    std::set<string> namespaces;
    void index_types(size_t first);
    Name import_target(const Import &u) const;
    string lookup_symbol(const Name &id, const Decl &scope, const std::map<string, size_t> &symbols) const;
    string lookup_type(const Name &id, const Decl &scope) const { return lookup_symbol(id, scope, named); }
    void resolve_types();
};
} // namespace covac

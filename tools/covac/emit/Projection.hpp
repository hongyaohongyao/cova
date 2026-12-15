#pragma once
#include "model/Subject.hpp"

namespace covac {
inline string line_directive(const Decl &d) {
    string filename;
    for (char c : d.file) {
        if (c == '"' || c == '\\')
            filename += '\\';
        filename += c;
    }
    return "#line " + std::to_string(d.line) + " \"" + filename + "\"\n";
}

string snippets(const Strings &, const string &indent = {});
// Non-owning output projection. A class becomes a transparent group in the
// implementation tree, with one shared envelope around all its definitions.
struct ProjectedSubject {
    Kind kind = Kind::Block;
    const Subject *origin = nullptr;
    string text;
    vector<ProjectedSubject> children;

    ProjectedSubject &scope(const Subject *block) {
        if (!block) return *this;
        auto &parent = scope(block->parent_block.get());
        if (parent.children.empty() || parent.children.back().origin != block)
            parent.children.push_back({Kind::Block, block});
        return parent.children.back();
    }
    ProjectedSubject &append(const Subject &s, bool implementation = false) {
        auto &parent = scope(s.parent_block.get());
        const auto k = implementation && record(s.kind) ? Kind::AnonymousBlock : s.kind;
        parent.children.push_back({k, &s});
        return parent.children.back();
    }
    string contents() const {
        string result = text;
        // Connected siblings (e.g. alternate branches) form a single unit
        // for pruning. An empty first arm must still guard a live second arm.
        for (size_t i = 0; i < children.size();) {
            string group;
            bool live = false;
            do {
                const auto &node = children[i++];
                const auto &wrap = node.origin->wrap;
                auto body = node.contents();
                live |= !body.empty();
                group += snippets(wrap.before) + body + snippets(wrap.after);
                if (!wrap.joins_next) break;
            } while (i < children.size());
            if (live) result += group;
        }
        return result;
    }
};

string header_text(const Decl &);
string function_text(const Decl &, bool, const string &indent = {});
string declaration_text(const Decl &, const string &, const string &indent = {});
string type_text(const Decl &);
void project_definition(ProjectedSubject &, const Subject &, const Name &);
} // namespace covac

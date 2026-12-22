#pragma once
#include "model/Subject.hpp"
#include <cstdint>

namespace covac::cst {
// Everything needed to apply processor edits after the parser has been released.
struct BindingData {
    bool ordered_snapshot = false;
    std::set<size_t> public_includes, directives;
    // Key wraps by tag position so nesting is independent of processor registration order.
    struct Layer { string before, after; bool joins_next = false; };
    std::map<size_t, std::map<size_t, vector<Layer>>> layers;
    std::map<size_t, Subject::Wrap> wraps;
    SourceDocument& document;
    string file;
    struct Tag { uint32_t begin, end, target, target_end; string location; };
    struct Block { uint32_t begin, open, close; string location; };
    vector<Tag> annotations;
    vector<Block> blocks;
    BindingData(SourceDocument &doc, const string &path) : document(doc), file(path) {}
    void replace(size_t begin, size_t end, string text) {
        const auto original = std::string_view(document.source).substr(begin, end - begin);
        for (size_t i = text.size(); i < original.size(); ++i)
            text += original[i] == '\n' ? '\n' : ' ';
        document.edits.push_back({begin, end, std::move(text)});
    }
};
} // namespace covac::cst

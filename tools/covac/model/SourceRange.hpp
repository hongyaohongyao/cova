#pragma once
#include "model/Name.hpp"
#include <string_view>

namespace covac {

// Project-owned storage survives the CST. Edits use the original byte coordinates.
struct SourceDocument {
    struct Edit { size_t begin, end; string replacement; };
    string source;
    vector<Edit> edits;
    void order(const string& file) {
        // Keep stacked insertions in binding order, before a replacement at the same byte.
        std::stable_sort(edits.begin(), edits.end(), [](auto& a, auto& b) {
            return a.begin == b.begin ? a.end < b.end : a.begin < b.begin;
        });
        for (size_t i=1; i<edits.size(); ++i)
            if (edits[i].begin < edits[i-1].end)
                throw std::runtime_error(file + ": overlapping processor edits");
    }
};

struct SourceRange {
    const SourceDocument* document = nullptr;
    size_t begin = 0, end = 0;

    explicit operator bool() const { return document && begin < end; }
    string read(bool trim = true) const {
        if (!*this) return {};
        const auto& source = document->source;
        const auto& edits = document->edits;
        auto it = std::lower_bound(edits.begin(), edits.end(), begin,
            [](const auto& edit, size_t pos) { return edit.begin < pos; });
        string result;
        size_t cursor = begin;
        for (; it != edits.end() && it->end <= end; ++it) {
            result.append(source, cursor, it->begin - cursor);
            result += it->replacement;
            cursor = it->end;
        }
        result.append(source, cursor, end - cursor);
        if (trim) {
            result.erase(result.find_last_not_of(" \t\r\n") + 1);
            const auto first = result.find_first_not_of(" \t\r\n");
            if (first != string::npos && first) result.erase(0, first);
        }
        return result;
    }
};
} // namespace covac

#pragma once
#include <filesystem>
#include <algorithm>
#include <cstddef>
#include <map>
#include <memory>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

namespace covac {
namespace fs = std::filesystem;
using std::string;
using std::vector;
using Strings = vector<string>;

struct Name {
    Strings parts;
    bool global = false;
    bool operator==(const Name &) const = default;
    bool empty() const { return parts.empty(); }
    bool single() const { return !global && parts.size() == 1; }
    const string &leaf() const { return parts.back(); }
    Name parent() const {
        auto n = *this;
        if (!n.empty())
            n.parts.pop_back();
        return n;
    }
    Name child(const string &id) const {
        auto n = *this;
        n.parts.push_back(id);
        return n;
    }
    Name append(const Name &tail) const {
        if (tail.global)
            return tail;
        auto n = *this;
        n.parts.insert(n.parts.end(), tail.parts.begin(), tail.parts.end());
        return n;
    }
    bool encloses(const Name &other) const {
        return parts.size() <= other.parts.size() &&
               std::equal(parts.begin(), parts.end(), other.parts.begin());
    }
    string key(const string &sep = "::") const {
        string out;
        for (const auto &id : parts) {
            if (!out.empty())
                out += sep;
            out += id;
        }
        return out;
    }
};
inline string namespace_block(const Name &ns, const string &body) {
    if (ns.empty())
        return body + "\n";
    string out;
    for (auto &segment : ns.parts)
        out += "namespace " + segment + " {\n";
    return out + body + "\n" + string(ns.parts.size(), '}') + "\n";
}
} // namespace covac

#pragma once
#include <algorithm>
#include <cstdint>
#include <fstream>
#include <string>
#include <vector>

namespace cova {
struct SourceSpan {
    std::size_t fileId = 0;
    std::size_t begin = 0;
    std::size_t end = 0;
    SourceSpan() = default;
    SourceSpan(std::size_t f, std::size_t b, std::size_t e) : fileId(f), begin(b), end(e) {}
};

struct SourceView {
    const char *data = nullptr;
    std::size_t size = 0;
    std::string str() const { return size ? std::string(data, size) : std::string(); }
    operator std::string() const { return str(); }
};

class SourceManager {
    std::vector<std::string> buffers_;

  public:
    std::size_t add(std::string code) {
        buffers_.push_back(std::move(code));
        return buffers_.size() - 1;
    }
    SourceView view(SourceSpan span) const {
        if (span.fileId >= buffers_.size())
            throw std::out_of_range("invalid Cova source file ID");
        const std::string &buffer = buffers_[span.fileId];
        if (span.begin > span.end || span.end > buffer.size())
            throw std::out_of_range("invalid Cova source span");
        SourceView result;
        result.data = buffer.data() + span.begin;
        result.size = span.end - span.begin;
        return result;
    }
};

namespace detail {
// One-based preorder indices. next is the first index outside the subtree.
struct CstRow {
    std::uint32_t begin, end, parent, next, kind, field, flags, target;
};
struct SyntaxTree {
    std::vector<std::string> names;
    std::vector<CstRow> nodes;
    std::vector<std::uint32_t> tags;
    void write(std::ostream &out) const {
        static_assert(sizeof(CstRow) == 32, "invalid CST layout");
        out << names.size() << ' ' << nodes.size() << ' ' << tags.size() << '\n';
        for (const auto &name : names)
            out << name << '\n';
        out.write(reinterpret_cast<const char *>(nodes.data()), nodes.size() * sizeof(CstRow));
        if (!tags.empty())
            out.write(reinterpret_cast<const char *>(tags.data()), tags.size() * sizeof(std::uint32_t));
    }
    void read(std::istream &in) {
        size_t a, b, c;
        if (!(in >> a >> b >> c) || in.get() != '\n' || !a || !b || c > b || b >= UINT32_MAX || a > 2 * b + 1)
            throw std::runtime_error("invalid CST header");
        names.resize(a);
        for (auto &name : names)
            std::getline(in, name);
        nodes.resize(b);
        tags.resize(c);
        in.read(reinterpret_cast<char *>(nodes.data()), b * sizeof(CstRow));
        if (c)
            in.read(reinterpret_cast<char *>(tags.data()), c * sizeof(std::uint32_t));
        for (size_t i = 0; i < b; ++i) {
            const auto &r = nodes[i];
            if (r.next <= i + 1 || r.next > b + 1 || r.parent > i || r.target > b || r.kind >= a ||
                r.field >= a || r.begin > r.end)
                throw std::runtime_error("invalid CST record");
        }
        for (auto id : tags)
            if (!id || id > b)
                throw std::runtime_error("invalid CST annotation");
    }
};
} // namespace detail
// Non-owning, valid for the lifetime of the immutable processor snapshot.
class CstNode {
    const detail::SyntaxTree *tree_;
    const SourceManager *sources_;
    size_t file_;
    std::uint32_t index_;
    const detail::CstRow &row() const {
        if (!index_)
            throw std::out_of_range("empty CST node");
        return tree_->nodes.at(index_ - 1);
    }
    CstNode at(std::uint32_t i) const { return CstNode(tree_, sources_, file_, i); }

  public:
    CstNode() : tree_(nullptr), sources_(nullptr), file_(0), index_(0) {}
    CstNode(const detail::SyntaxTree *t, const SourceManager *s, size_t file, std::uint32_t i)
        : tree_(t), sources_(s), file_(file), index_(i) {}
    explicit operator bool() const { return index_ != 0; }
    bool operator==(CstNode other) const { return index_ == other.index_ && (!index_ || tree_ == other.tree_); }
    bool operator!=(CstNode other) const { return !(*this == other); }
    SourceSpan span() const { return SourceSpan(file_, row().begin, row().end); }
    std::string text() const {
        auto s = span();
        return sources_->view(s).str();
    }
    const std::string &type() const {
        auto k = row().kind;
        return tree_->names.at(k);
    }
    const std::string &fieldName() const {
        auto k = row().field;
        return tree_->names.at(k);
    }
    bool named() const { return (row().flags & 1) != 0; }
    bool extra() const { return (row().flags & 2) != 0; }
    CstNode parent() const { return at(row().parent); }
    CstNode subject() const { return at(row().target); }
    CstNode firstChild() const { return index_ + 1 < row().next ? at(index_ + 1) : CstNode(); }
    CstNode nextSibling() const {
        return row().parent && row().next < parent().row().next ? at(row().next) : CstNode();
    }
    CstNode field(const std::string &key) const {
        for (auto n = firstChild(); n; n = n.nextSibling())
            if (n.fieldName() == key)
                return n;
        return {};
    }
    std::vector<CstNode> children(bool namedOnly = false) const {
        std::vector<CstNode> result;
        for (auto n = firstChild(); n; n = n.nextSibling())
            if (!namedOnly || n.named())
                result.push_back(n);
        return result;
    }
    std::vector<CstNode> arguments() const {
        auto args = field("arguments");
        std::vector<CstNode> result;
        if (args)
            for (auto n = args.firstChild(); n; n = n.nextSibling())
                if (n.named() && !n.extra())
                    result.push_back(n);
        return result;
    }
};
} // namespace cova

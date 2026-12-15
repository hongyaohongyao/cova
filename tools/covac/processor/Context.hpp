#pragma once
#include "model/Snapshot.hpp"
#include "detail/patch.hpp"

namespace cova {
class Context {
    std::string origin_;
    const Snapshot& snapshot_;
    std::vector<Emission> patches_;
    static std::string key(CstNode tag) {
        return std::to_string(tag.span().fileId) + ":" + std::to_string(tag.span().begin);
    }
    struct HasAnnotation {
        std::string name;
        bool operator()(const Annotated& node) const { return node.has(name); }
    };
    template<class Range> using Matching = detail::Selection<Range, HasAnnotation>;
    using Fields = detail::Members<Class, Field>;
    using Methods = detail::Members<Class, Method>;

public:
    Context(std::string origin, const Snapshot& project)
        : origin_(std::move(origin)), snapshot_(project) {}
    // All processors see the original CST. Patches are applied only after dispatch.
    CstNode root(std::size_t fileId) const {
        return CstNode(&snapshot_.syntax.at(fileId), snapshot_.sources.get(), fileId, 1);
    }
    std::vector<CstNode> roots() const {
        std::vector<CstNode> result;
        for (std::size_t f = 0; f < snapshot_.syntax.size(); ++f) result.push_back(root(f));
        return result;
    }
    std::vector<CstNode> annotations(const std::string& name = "") const {
        std::vector<CstNode> result;
        for (std::size_t f = 0; f < snapshot_.syntax.size(); ++f) {
            const auto& tree = snapshot_.syntax[f];
            for (auto i : tree.tags) {
                CstNode tag(&tree, snapshot_.sources.get(), f, i);
                if (name.empty() || tag.field("name").text() == name) result.push_back(tag);
            }
        }
        return result;
    }
    CstNode cst(const Annotated& subject) const {
        const auto span = subject.sourceSpan;
        if (span.fileId >= snapshot_.syntax.size() || span.begin >= span.end) return {};
        const auto& tree = snapshot_.syntax[span.fileId];
        auto it = std::lower_bound(tree.nodes.begin(), tree.nodes.end(), span.begin,
            [](const detail::CstRow& row, std::size_t pos) { return row.begin < pos; });
        for (; it != tree.nodes.end() && it->begin == span.begin; ++it) {
            if (it->parent && (it->flags & 1)) {
                CstNode n(&tree, snapshot_.sources.get(), span.fileId, std::uint32_t(it - tree.nodes.begin()+1));
                return n.subject() ? n.subject() : n;
            }
        }
        return {};
    }
    void addInclude(CstNode tag, const std::string& path) {
        if (path.empty() || path.find_first_of("\r\n<>\\\"") != std::string::npos || path.find('\0') != std::string::npos)
            error(tag, "expected a nonempty literal include path using /");
        auto line = "#include <" + path + ">";
        patches_.push_back({patch::Include, key(tag), line});
    }
    void directive(CstNode tag, std::string code) {
        patches_.push_back({patch::Directive, key(tag), std::move(code)});
    }
    void wrap(CstNode tag, std::string before, std::string after, bool joinsNext = false) {
        patches_.push_back({patch::Begin, key(tag), std::move(before)});
        patches_.push_back({joinsNext ? patch::Continue : patch::End, key(tag), std::move(after)});
    }
    [[noreturn]] void error(CstNode tag, const std::string& message) const {
        error("CST " + key(tag) + " " + message);
    }
    Context(std::string, Snapshot&&) = delete;
    // Preserve the previous pointer form for native callers with a snapshot.
    Context(std::string origin, const Snapshot* project)
        : Context(std::move(origin), project ? *project : throw std::invalid_argument("missing snapshot")) {}

    const Class* findClass(const std::string& qualified) const { return snapshot_.findClass(qualified); }
    const std::vector<Class>& classes() const { return snapshot_.types; }
    const std::vector<Function>& functions() const { return snapshot_.functions; }
    // Flatten lazily. Queries never copy a class, member or annotation.
    Fields fields() const { return detail::flatten(classes(), &Class::fields); }
    Methods methods() const { return detail::flatten(classes(), &Class::methods); }
    Matching<const std::vector<Class>&> classes(std::string name) const {
        return {classes(), HasAnnotation{std::move(name)}};
    }
    Matching<Fields> fields(std::string name) const {
        return {fields(), HasAnnotation{std::move(name)}};
    }
    Matching<Methods> methods(std::string name) const {
        return {methods(), HasAnnotation{std::move(name)}};
    }
    Matching<const std::vector<Function>&> functions(std::string name) const {
        return {functions(), HasAnnotation{std::move(name)}};
    }

    // Raw snippets are emitted after dependency analysis. Use addMember for
    // ordinary Cova declarations that need parsing or out-of-line definitions.
    void insertCpp(CppPosition position, std::string code) {
        if (!position.id_) error("insertCpp requires a declaration from the project snapshot");
        if (code.find('\0') != std::string::npos) error("insertCpp cannot emit a null byte");
        if (code.empty()) return;
        patches_.push_back({patch::Insert, position.placement_ + std::to_string(position.id_), std::move(code)});
    }
    void addMember(std::string owner, std::string code) {
        if (owner.empty()) error("addMember requires a qualified class or struct name");
        patches_.push_back({patch::Member, std::move(owner), std::move(code)});
    }
    // Processors have no implicit current file. Use a project record or type
    // alias as the anchor for a declaration in its source unit and namespace.
    void addDeclaration(std::string owner, std::string code) {
        if (owner.empty()) error("addDeclaration requires a qualified class or struct name");
        patches_.push_back({patch::Declaration, std::move(owner), std::move(code)});
    }
    void addUnit(std::string path, std::string code) {
        patches_.push_back({patch::Unit, std::move(path), std::move(code)});
    }

    [[noreturn]] void error(const std::string& message) const { throw std::runtime_error(message); }
    void warning(const std::string& message) const {
        std::cerr << origin_ << ": warning: " << message << '\n';
    }
    const std::vector<Emission>& patches() const noexcept { return patches_; }
};
} // namespace cova

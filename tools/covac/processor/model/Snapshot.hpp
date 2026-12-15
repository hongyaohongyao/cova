#pragma once
#include "Records.hpp"

namespace cova {
struct Snapshot {
    std::vector<detail::SyntaxTree> syntax;
    void loadSyntax(const std::string& path, std::size_t count) {
        std::ifstream in;
        in.exceptions(std::ios::failbit | std::ios::badbit);
        in.open(path.c_str(), std::ios::binary);
        syntax.resize(count);
        for (auto& tree : syntax) tree.read(in);
        if (in.peek() != EOF) throw std::runtime_error("unexpected CST data");
    }
    std::shared_ptr<SourceManager> sources = std::make_shared<SourceManager>();
    std::vector<Class> types;
    std::vector<Function> functions;

    // Finish all vector growth before linking. Native builders that change
    // the records or type references must relink before creating Context.
    void linkTypes() {
        // Rebind after copying/moving the snapshot. All nodes share one
        // manager, while SourceSpan remains a small value object.
        for (auto& cls : types) {
            cls.sourceManager = sources.get();
            for (auto& field : cls.fields) field.sourceManager = sources.get();
            for (auto& method : cls.methods) method.sourceManager = sources.get();
        }
        for (auto& fn : functions) fn.sourceManager = sources.get();
        index_.clear();
        index_.reserve(2 * types.size());
        for (std::size_t i = 0; i < types.size(); ++i) {
            const auto& name = types[i].qualified;
            if (!name.empty() && !index_.emplace(name, i).second && !types[i].conditionalAlternative)
                throw std::runtime_error("duplicate class " + name);
            if (!name.empty()) index_.emplace("::" + name, i);
        }
        for (auto& cls : types) {
            for (auto& base : cls.bases) link(base);
            for (auto& field : cls.fields) link(field.type);
            for (auto& method : cls.methods) linkCallable(method);
        }
        for (auto& fn : functions) linkCallable(fn);
    }
    void linkBases() { linkTypes(); } // Existing native builders.

    const Class* findClass(const std::string& name) const {
        if (name.empty()) return nullptr;
        const auto it = index_.find(name);
        return it == index_.end() ? nullptr : &types.at(it->second);
    }

    Snapshot() = default;
    Snapshot(std::vector<Class> records, std::vector<Function> globals = {})
        : types(std::move(records)), functions(std::move(globals)) { linkTypes(); }
    // Copies must point into the new snapshot. Moving a vector with its
    // default allocator transfers ownership of the original storage.
    Snapshot(const Snapshot& rhs) : syntax(rhs.syntax), sources(rhs.sources), types(rhs.types), functions(rhs.functions) { linkTypes(); }
    Snapshot& operator=(const Snapshot& rhs) {
        if (this != &rhs) *this = Snapshot(rhs);
        return *this;
    }
    Snapshot(Snapshot&& rhs) noexcept
        : syntax(std::move(rhs.syntax)), sources(std::move(rhs.sources)), types(std::move(rhs.types)),
          functions(std::move(rhs.functions)) { linkTypes(); }
    Snapshot& operator=(Snapshot&& rhs) noexcept {
        if (this != &rhs) {
            syntax = std::move(rhs.syntax);
            sources = std::move(rhs.sources);
            types = std::move(rhs.types);
            functions = std::move(rhs.functions);
            linkTypes();
        }
        return *this;
    }

private:
    void link(TypeRef& ref) const {
        ref.pointerDepth = ref.pointers.size();
        ref.isArray = !ref.arrayDimensions.empty();
        ref.declaration = findClass(ref.qualified);
        if (!ref.qualified.empty() && !ref.declaration)
            throw std::runtime_error("missing type declaration " + ref.qualified);
    }
    void linkCallable(detail::Callable& fn) const {
        link(fn.returnType);
        for (auto& param : fn.parameters) link(param.type);
    }
    std::unordered_map<std::string, std::size_t> index_;
};

} // namespace cova

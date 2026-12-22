#pragma once
#include "model/Project.hpp"
#include <cstring>
#include <type_traits>

namespace covac::cache {
// Local binary records are specific to this compiler build. Never persist a pointer,
// project index, or the object representation of an owning C++ type.
template<bool reading>
class Archive {
    string &bytes;
    size_t cursor = 0;
    SourceDocument &doc;
    const size_t unit, first;
    std::map<size_t, std::shared_ptr<Subject>> blocks;

    void check(bool ok) const {
        if (!ok) throw std::runtime_error("invalid file cache");
    }
    void transfer(void *data, size_t size) {
        if (!size) return;
        if constexpr (reading) {
            check(size <= bytes.size() - cursor);
            std::memcpy(data, bytes.data() + cursor, size);
            cursor += size;
        } else bytes.append(static_cast<const char *>(data), size);
    }
    template<class T> requires (std::is_integral_v<T> || std::is_enum_v<T>)
    void value(T &v) { transfer(&v, sizeof v); }
    void value(bool &v) {
        uint8_t flag = v;
        value(flag);
        check(flag <= 1);
        v = flag != 0;
    }
    template<class T> void sequence(T &v) {
        using E = typename T::value_type;
        constexpr bool flat = std::is_same_v<E, char> || std::is_same_v<E, uint32_t> ||
                              std::is_same_v<E, cova::detail::CstRow>;
        size_t n = v.size();
        value(n);
        if constexpr (reading) {
            check(n <= (bytes.size() - cursor) / (flat ? sizeof(E) : 1));
            v.resize(n);
        }
        if constexpr (flat) transfer(v.data(), n * sizeof(E));
        else for (auto &item : v) value(item);
    }
    void value(string &s) { sequence(s); }
    template<class T> void value(vector<T> &v) { sequence(v); }
    template<class... T> void fields(T &...v) { (value(v), ...); }

    void value(Name &n) { fields(n.parts, n.global); }
    void value(SourceRange &r) {
        fields(r.begin, r.end);
        if constexpr (reading) {
            check(r.begin <= r.end && r.end <= doc.source.size());
            r.document = &doc;
        }
    }
    void value(Import &v) {
        size_t relative = v.before - first;
        fields(v.ns, v.code, v.target, v.wildcard, relative);
        if constexpr (reading) v.before = first + relative;
    }
    void value(ScopedSource &v) { fields(v.ns, v.range, v.raw); }
    void value(cova::PointerQualifier &q) { fields(q.isConst, q.isVolatile); }
    void value(TypeSpec &t) {
        fields(t.id, t.spelling, t.name, t.qualified, t.isConst, t.isVolatile, t.pointers,
               t.arrayDimensions, t.isLValueReference, t.isRValueReference, t.isPartial);
    }
    void value(BaseSpec &b) { fields(static_cast<TypeSpec &>(b), b.access, b.is_virtual); }
    void value(ParameterSpec &p) { fields(p.name, p.default_value, p.type); }
    void value(Attribute::Argument &a) { fields(a.key, a.kind, a.spelling); }
    void value(Attribute &a) { fields(a.name, a.args, a.origin); }
    void value(Subject::Reference &r) {
        fields(r.qualified, r.implementation, r.body, r.pointer, r.template_argument,
               r.smart_pointer, r.call, r.scope);
    }
    void value(Subject::Definition::Part &p) { fields(p.range, p.trim_default); }
    void value(Subject::Definition &d) {
        fields(d.kind, d.scope, d.result, d.declarator, d.initializer, d.body, d.nested_type, d.trailing);
    }
    void value(std::shared_ptr<Subject> &parent) {
        size_t id = parent ? parent->source_begin : string::npos;
        value(id);
        if (id == string::npos) return;
        auto [it, added] = blocks.try_emplace(id, parent);
        if constexpr (reading) {
            if (added) it->second = std::make_shared<Subject>();
            parent = it->second;
        }
        if (added) value(*parent);
    }
    void value(Subject &d) {
        if constexpr (reading) d.source_file_id = d.unit = unit;
        fields(d.ns, d.kind, d.name, d.access, d.initializer, d.type, d.parameters,
               d.is_static, d.is_virtual, d.is_const, d.is_override, d.is_final, d.is_constructor,
               d.is_destructor, d.is_mutable, d.is_constexpr, d.is_inline, d.is_thread_local,
               d.is_explicit, d.is_consteval, d.is_noexcept, d.is_volatile, d.is_pure_virtual,
               d.is_deleted, d.is_defaulted, d.is_lvalue_qualified, d.is_rvalue_qualified,
               d.noexcept_expression, d.explicit_expression, d.bit_width, d.alias_target,
               d.definition, d.has_default_argument, d.parent_block, d.wrap.before, d.wrap.after,
               d.wrap.joins_next, d.declaration, d.synthetic_forward, d.anchor, d.raw_section,
               d.file, d.source_begin, d.source_end, d.line, d.uses, d.attrs, d.bases, d.body_offset, d.members);
    }
    void value(cst::BindingData::Tag &t) { fields(t.begin, t.end, t.target, t.target_end, t.location); }
    void value(cst::BindingData::Block &b) { fields(b.begin, b.open, b.close, b.location); }
    void value(SourceDocument::Edit &e) { fields(e.begin, e.end, e.replacement); }

public:
    Archive(string &data, Project &p, size_t start)
        : bytes(data), doc(p.sources.back()), unit(p.units.size()-1), first(start) {
        auto &u = p.units.back();
        fields(u.ordered, u.includes, u.imports, u.private_imports, u.implementation_preamble, doc.edits);
        if (p.deferred) {
            auto &b = p.bindings.back();
            auto &s = p.syntax_snapshots.back();
            fields(b.ordered_snapshot, b.annotations, b.blocks, s.names, s.nodes, s.tags);
        }
        size_t count = p.decls.size() - first;
        value(count);
        if constexpr (reading) {
            check(count <= (bytes.size() - cursor) / 32);
            p.decls.resize(first + count);
        }
        for (size_t i = first; i < p.decls.size(); ++i) value(p.decls[i]);
        if constexpr (reading) check(cursor == bytes.size());
    }
};
} // namespace covac::cache

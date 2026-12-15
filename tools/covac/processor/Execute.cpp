#include "Compiler.hpp"
#include <charconv>
#include <sstream>
#include "processor/annotation.hpp"

namespace covac {
namespace {
void arguments(cova::Annotation& tag, const Attribute& a) {
    for (const auto& arg : a.args) {
        auto put = [&](auto value) {
            if (arg.key.empty()) tag.add(std::move(value));
            else tag.set(arg.key, std::move(value));
        };
        const auto& text = arg.spelling;
        if (arg.kind == "true" || arg.kind == "false") {
            put(text == "true");
        } else if (arg.kind == "string_literal" && text.front() == '"') {
            string value;
            for (size_t i=1; i+1<text.size(); ++i) {
                if (text[i] != '\\') { value += text[i]; continue; }
                switch (text.at(++i)) {
                case 'n': value += '\n'; break;
                case 'r': value += '\r'; break;
                case 't': value += '\t'; break;
                case '\\': case '"': case '\'': value += text[i]; break;
                default: error(a.origin, "unsupported escape in annotation string");
                }
            }
            put(value);
        } else if (arg.kind == "number_literal") {
            const auto end = text.data()+text.size();
            int n;
            auto integer = std::from_chars(text.data(), end, n);
            if (integer.ec == std::errc{} && integer.ptr == end) { put(n); continue; }
            double real;
            auto decimal = std::from_chars(text.data(), end, real);
            if (decimal.ec != std::errc{} || decimal.ptr != end)
                error(a.origin, "unsupported annotation number: " + text);
            put(real);
        } else {
            put(cova::Expression{text});
        }
    }
}

template<class Node>
void common(Node& node, const Decl& d) {
    node.sourceId = d.source_id;
    node.sourceSpan = {d.source_file_id, d.source_begin, d.source_end};
    node.name = d.name;
    node.origin = d.origin();
    for (const auto& a : d.attrs)
        arguments(node.addAnnotation(a.name), a);
}

template<class Node>
void callable(Node& f, const Decl& d, const string& owner) {
    common(f, d);
    f.owner = owner;
    f.access = d.access;
    static_cast<cova::TypeData&>(f.returnType) = d.type;
    f.signature = d.signature();
    f.isInline = d.is_inline;
    f.isConstexpr = d.is_constexpr;
    f.isConsteval = d.is_consteval;
    f.isNoexcept = d.is_noexcept;
    f.noexceptExpression = d.noexcept_expression.read();
    f.isDeleted = d.is_deleted;
    f.isDefaulted = d.is_defaulted;
    for (const auto& param : d.parameters) {
        auto& arg = f.parameters.emplace_back();
        arg.name = param.name;
        static_cast<cova::TypeData&>(arg.type) = param.type;
        arg.defaultValue = param.default_value.read();
    }
}

void members(cova::Class& cls, const Decl& d) {
    for (const auto& m : d.members) {
        if (m.kind == Kind::Field) {
            auto& f = cls.fields.emplace_back();
            common(f, m);
            f.owner = cls.qualified;
            f.access = m.access;
            static_cast<cova::TypeData&>(f.type) = m.type;
            f.isInline = m.is_inline;
            f.isConstexpr = m.is_constexpr;
            f.isStatic = m.is_static;
            f.initializer = m.initializer.read();
            f.bitWidth = m.bit_width.read();
            f.isMutable = m.is_mutable;
            f.isThreadLocal = m.is_thread_local;
        } else if (m.kind == Kind::Method) {
            auto& f = cls.methods.emplace_back();
            callable(f, m, cls.qualified);
            f.isStatic = m.is_static;
            f.isVirtual = m.is_virtual;
            f.isConst = m.is_const;
            f.isOverride = m.is_override;
            f.isFinal = m.is_final;
            f.isConstructor = m.is_constructor;
            f.isDestructor = m.is_destructor;
            f.isExplicit = m.is_explicit;
            f.explicitExpression = m.explicit_expression.read();
            f.isVolatile = m.is_volatile;
            f.isPureVirtual = m.is_pure_virtual;
            f.isLValueQualified = m.is_lvalue_qualified;
            f.isRValueQualified = m.is_rvalue_qualified;
        }
    }
}

void project_snapshot(Project& p, cova::Snapshot& s) {
    s.syntax = std::move(p.syntax_snapshots);
    for (auto& source : p.sources) s.sources->add(source.source);
    for (const auto& d : p.decls) {
        if (d.kind == Kind::Function) {
            auto& f = s.functions.emplace_back();
            callable(f, d, {});
            f.qualified = d.key();
        }
        if (!record(d.kind) && d.kind != Kind::Alias) continue;
        auto& cls = s.types.emplace_back();
        common(cls, d);
        cls.qualified = d.key();
        cls.isStruct = d.kind == Kind::Struct;
        if (cls.isStruct) cls.kind = cova::ClassKind::Struct;
        if (d.kind == Kind::Alias) cls.kind = cova::ClassKind::Alias;
        const auto first = p.named.find(cls.qualified);
        cls.conditionalAlternative = first != p.named.end() && &p.decls[first->second] != &d && p.units[d.unit].ordered;
        for (auto& b : d.bases) {
            auto& base = cls.bases.emplace_back(b.spelling, b.name, b.qualified, b.access, b.is_virtual);
            base.isPartial = b.isPartial;
        }
        members(cls, d);
    }
    s.linkTypes();
}
} // namespace

vector<vector<Patch>> run_processors(Project& p, const Options& opt, size_t& executed) {
    cova::Snapshot snapshot;
    project_snapshot(p, snapshot);
    vector<vector<Patch>> results(opt.processors.size()+1);
    for (const auto& entry : cova::detail::processorList()) {
        const auto id = entry.source;
        const string origin = id ? opt.processors.at(id-1).generic_string() : "Cova builtins";
        cova::Context ctx(origin, snapshot);
        try { entry.invoke(ctx); }
        catch (const std::exception& e) { error(origin, e.what()); }
        catch (...) { error(origin, "non-standard exception"); }
        if (id) ++executed;
        const auto& patches = ctx.patches();
        results[id].insert(results[id].end(), patches.begin(), patches.end());
    }
    return results;
}
} // namespace covac

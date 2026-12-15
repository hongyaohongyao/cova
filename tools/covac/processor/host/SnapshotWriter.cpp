#include "processor/host/Program.hpp"
#include <sstream>

namespace covac {
namespace {
// Encode source spellings as data. Only definitions and explicit annotation
// arguments are pasted as executable C++ in the generated host program.
string literal(const string& text) {
    // Escaped bytes can expand to four source characters. Keep each
    // individual token below MSVC's literal limit, including UTF-8 input.
    constexpr size_t chunk = 3072;
    if (text.size() > chunk) {
        string result = "std::string()";
        for (size_t i = 0; i < text.size(); i += chunk)
            result += "\n.append(" + literal(text.substr(i, chunk)) + ")";
        return result;
    }
    string out = "\"";
    for (unsigned char ch : text) {
        if (ch < 32 || ch >= 127) {
            out += '\\';
            out += char('0' + (ch >> 6));
            out += char('0' + ((ch >> 3) & 7));
            out += char('0' + (ch & 7));
        } else {
            if (ch == '\\' || ch == '"') out += '\\';
            out += char(ch);
        }
    }
    return out + "\"";
}

void source_line(std::ostream& out, const string& origin) {
    const auto colon = origin.rfind(':');
    if (colon != string::npos && colon + 1 < origin.size() &&
        origin.find_first_not_of("0123456789", colon + 1) == string::npos) {
        out << "#line " << origin.substr(colon + 1) << ' ' << literal(origin.substr(0, colon)) << '\n';
    }
}

// Assign members explicitly. SDK nodes inherit Annotated and cannot use
// derived aggregate initialization on a C++11 host.
void emit_node(std::ostream& out, const Decl& d, const string& container,
               const string& owner = {}) {
    out << "        current = " << literal(d.origin()) << ";\n";
    source_line(out, d.origin());
    out << "        { " << container << ".emplace_back(); auto& node = " << container << ".back();\n"
        << "          node.sourceId = " << d.source_id << ";\n"
        << "          node.sourceSpan = ::cova::SourceSpan{" << d.source_file_id << ", "
        << d.source_begin << ", " << d.source_end << "};\n";
    auto assign = [&](const char* field, const string& value) {
        if (!value.empty())
            out << "          node." << field << " = " << literal(value) << ";\n";
    };
    assign("name", d.name);
    assign("origin", d.origin());
    if (record(d.kind) || d.kind == Kind::Alias || d.kind == Kind::Function)
        assign("qualified", d.key());
    if (d.kind == Kind::Alias) out << "          node.kind = ::cova::ClassKind::Alias;\n";
    if (record(d.kind) || d.kind == Kind::Alias) {
        if (d.kind == Kind::Struct)
            out << "          node.isStruct = true; node.kind = ::cova::ClassKind::Struct;\n";
        for (const auto& base : d.bases) {
            out << "          node.bases.emplace_back(" << literal(base.spelling) << ", "
                << literal(base.name) << ", "
                << literal(base.qualified) << ", " << literal(base.access) << ", "
                << (base.is_virtual ? "true" : "false") << ");\n";
            if (base.isPartial) out << "          node.bases.back().isPartial = true;\n";
        }
    } else {
        assign("owner", owner);
        assign("access", d.access);
        auto emit_type = [&](const char* target, const TypeSpec& type) {
            if (type.spelling.empty()) return;
            out << "          " << target << " = ::cova::TypeRef(" << literal(type.spelling)
                << ", " << literal(type.name) << ", " << literal(type.qualified) << ");\n";
            if (type.isConst) out << "          " << target << ".isConst = true;\n";
            if (type.isVolatile) out << "          " << target << ".isVolatile = true;\n";
            for (const auto& pointer : type.pointers)
                out << "          " << target << ".pointers.emplace_back("
                    << (pointer.isConst ? "true" : "false") << ", "
                    << (pointer.isVolatile ? "true" : "false") << ");\n";
            if (type.isLValueReference)
                out << "          " << target << ".isLValueReference = true;\n";
            if (type.isRValueReference)
                out << "          " << target << ".isRValueReference = true;\n";
            for (const auto& bound : type.arrayDimensions)
                out << "          " << target << ".arrayDimensions.emplace_back(" << literal(bound) << ");\n";
            if (type.isPartial) out << "          " << target << ".isPartial = true;\n";
        };
        auto flag = [&](const char* field, bool value) {
            if (value) out << "          node." << field << " = true;\n";
        };
        flag("isInline", d.is_inline);
        flag("isConstexpr", d.is_constexpr);
        if (d.kind != Kind::Function) flag("isStatic", d.is_static);
        if (d.kind == Kind::Field) {
            emit_type("node.type", d.type);
            assign("initializer", d.initializer);
            assign("bitWidth", d.bit_width);
            flag("isMutable", d.is_mutable);
            flag("isThreadLocal", d.is_thread_local);
        } else {
            emit_type("node.returnType", d.type);
            assign("signature", d.header);
            for (const auto& param : d.parameters) {
                out << "          { node.parameters.emplace_back(); auto& arg = node.parameters.back();\n"
                    << "          arg.name = " << literal(param.name) << ";\n";
                emit_type("arg.type", param.type);
                if (!param.default_value.empty())
                    out << "          arg.defaultValue = " << literal(param.default_value) << ";\n";
                out << "          }\n";
            }
            flag("isConsteval", d.is_consteval);
            flag("isNoexcept", d.is_noexcept);
            assign("noexceptExpression", d.noexcept_expression);
            flag("isDeleted", d.is_deleted);
            flag("isDefaulted", d.is_defaulted);
            if (d.kind == Kind::Method) {
                flag("isVirtual", d.is_virtual);
                flag("isConst", d.is_const);
                flag("isOverride", d.is_override);
                flag("isFinal", d.is_final);
                flag("isConstructor", d.is_constructor);
                flag("isDestructor", d.is_destructor);
                flag("isExplicit", d.is_explicit);
                assign("explicitExpression", d.explicit_expression);
                flag("isVolatile", d.is_volatile);
                flag("isPureVirtual", d.is_pure_virtual);
                flag("isLValueQualified", d.is_lvalue_qualified);
                flag("isRValueQualified", d.is_rvalue_qualified);
            }
        }
    }
    for (const auto& a : d.attrs) {
        source_line(out, a.origin);
        out << "          ::cova::detail::Arguments{node.addAnnotation(" << literal(a.name) << ')';
        if (!a.args.empty()) out << ", " << a.args;
        out << "};\n";
    }
    out << "        }\n";
}

void emit_snapshot(std::ostream& out, const Project& project) {

    // Bound the number of temporary objects and cleanup states per
    // host function without changing the order or identity of snapshot nodes.
    size_t count = 0;
    auto batch = [&] {
        if (count && count % 64 == 0) out << "        }();\n";
        if (count++ % 64 == 0) out << "        [&]() {\n";
    };
    for (const auto& source : project.sources) {
        batch();
        out << "        project.sources->add(" << literal(source) << ");\n";
    }
    for (const auto& d : project.decls) {
        if (d.kind == Kind::Function) {
            batch();
            emit_node(out, d, "project.functions");
        }
        if (!record(d.kind) && d.kind != Kind::Alias) continue;
        batch();
        emit_node(out, d, "project.types");
        const auto first = project.named.find(d.key());
        if (first != project.named.end() && &project.decls[first->second] != &d && project.units[d.unit].ordered)
            out << "        project.types.back().conditionalAlternative = true;\n";
        for (const auto& m : d.members) {
            if (m.kind == Kind::Field || m.kind == Kind::Method) {
                batch();
                emit_node(out, m, "project.types.back()." + spelling(m.kind) + "s", d.key());
            }
        }
    }
    if (count) out << "        }();\n";
    out << "        project.linkTypes();\n";
}

} // namespace
Program processor_source(const Project& project, const Options& options) {
    const auto& processors = options.processors;
    Program program;
    std::ostringstream out;
    out << "#include <annotation.hpp>\n#include <detail/builtins.hpp>\n#include <detail/driver.hpp>\n";

    // The driver owns the built-ins. Each user source gets its own translation
    // unit and a file index for patch routing, independent of processor types.
    for (size_t i = 0; i < processors.size(); ++i) {
        const auto path = processors[i].generic_string();
        if (path.find_first_of("\"\n\r") != string::npos)
            error(path, "invalid processor include path");
        const auto rel = processors[i].lexically_relative(options.processor_root);
        const bool free_function = !rel.empty() && *rel.begin() != "..";
        std::ostringstream wrapper;
        wrapper << "#define COVA_SOURCE_INDEX " << i + 1 << "\n#include <annotation.hpp>\n";
        if (free_function) wrapper << "static void process(cova::Context&);\n";
        wrapper << "#include \"" << path << "\"\n";
        if (free_function)
            wrapper << "static const ::cova::detail::Registration native_entry("
                    << i+1 << ", " << literal(path) << ", &process);\n";
        program.extra_sources.push_back(wrapper.str());
    }

    out << "int main(int argc, char** argv) {\n";
    out << "        const char* sources[] = {\"Cova builtins\"";
    for (const auto& file : processors) out << ", " << literal(file.generic_string());
    out << "};\n";
    out << "    return cova::driver::run(argc, argv, sources, [&](cova::Snapshot& project, const char*& current) {\n";
    emit_snapshot(out, project);
    out << "        project.loadSyntax(std::string(argv[1]) + \".cst\", " << project.syntax_snapshots.size() << ");\n";
    out << "    });\n}\n";
    program.main = out.str();
    return program;
}
} // namespace covac

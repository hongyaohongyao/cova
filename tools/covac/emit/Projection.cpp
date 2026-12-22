#include "emit/Projection.hpp"
#include <functional>
#include <sstream>

namespace covac {
// Indent only the first line. Subsequent lines can belong to a raw string.
string snippets(const Strings &parts, const string &indent) {
    string out;
    for (const auto &code : parts) {
        if (code.empty())
            continue;
        out += indent + code;
        if (code.back() != '\n')
            out += '\n';
    }
    return out;
}

string header_text(const Decl &d) {
    using K = Decl::Definition::Kind;
    if (!d.has_header()) return {};
    if (d.synthetic_forward != Kind::Skip)
        return spelling(d.synthetic_forward) + " " + d.name + ";";
    if (d.definition.kind == K::global)
        return "extern " + d.definition.declarator.front().range.read() + ";";
    if (d.definition.kind == K::constant && !d.is_inline)
        return "#if defined(__cpp_inline_variables)\ninline\n#endif\n" + d.signature();
    return d.signature();
}

static string implementation_text(const Decl &d, size_t &offset) {
    const auto &def = d.definition;
    if (!d.has_impl()) return {};
    if (def.kind != Decl::Definition::Kind::callable)
        return d.declaration.read(!d.raw_section);

    const auto scope = def.scope.key();
    string result, declarator, out;
    for (const auto &part : def.result)
        result += part.read();
    if (def.qualify_result)
        result.insert(def.nested_type, scope + "::");
    if (!result.empty())
        out = def.trailing ? "auto " : result + " ";
    if (!scope.empty()) out += scope + "::";
    for (const auto &part : def.declarator) {
        auto text = part.range.read(false);
        if (part.trim_default) text.erase(text.find_last_not_of(" \t") + 1);
        declarator += text;
    }
    declarator.erase(declarator.find_last_not_of(" \t\r\n") + 1);
    out += declarator;
    if (def.trailing && !result.empty()) out += " -> " + result;
    if (!def.body) return out + " = default;";
    if (def.initializer) out += " " + def.initializer.read();
    out += " ";
    offset = out.size();
    return out + def.body.read();
}

string function_text(const Decl &d, bool implementation, const string &indent) {
    size_t offset = d.body_offset;
    const auto text = implementation ? implementation_text(d, offset) : header_text(d);
    const bool body_in_cpp = d.has_impl();
    if (offset == string::npos || implementation != body_in_cpp ||
        (d.inserts.start.empty() && d.inserts.end.empty()))
        return text;

    const auto inner = indent + "    ";
    string out = text.substr(0, offset + 1) + "\n" + snippets(d.inserts.start, inner);
    // Re-indent one-line bodies without touching internal whitespace or
    // multiline raw literals. Keep the last newline even after a // comment.
    const auto body = text.substr(offset + 1, text.size() - offset - 2);
    const auto last = body.find_last_not_of(" \t\r\n");
    if (last != string::npos) {
        if (body.find('\n') == string::npos) {
            const auto first = body.find_first_not_of(" \t\r");
            out += inner + body.substr(first, last - first + 1) + "\n";
        } else {
            const auto first = body.find_first_not_of("\r\n");
            out += body.substr(first, last - first + 1) + "\n";
        }
    }
    return out + snippets(d.inserts.end, inner) + indent + "}";
}

string declaration_text(const Decl &d, const string &text, const string &indent) {
    string out = snippets(d.inserts.before, indent) + indent + text;
    if (!d.inserts.after.empty()) {
        out += "\n" + snippets(d.inserts.after, indent);
        out.pop_back(); // The caller terminates the declaration with a newline.
    }
    return out;
}
void project_definition(ProjectedSubject &parent, const Subject &s, const Name &ns) {
    // Consumed annotation nodes must not interrupt adjacent conditional arms.
    if (s.kind == Kind::Skip) return;
    auto &node = parent.append(s, true);
    for (const auto &m : s.members)
        project_definition(node, m, ns);
    if (!s.has_impl()) return;
    const bool qualified = s.kind == Kind::Function || s.kind == Kind::Method;
    node.text = namespace_block(qualified ? Name{} : ns, line_directive(s) + function_text(s, true)) + "\n";
}

string type_text(const Decl &d) {
    if (!record(d.kind))
        return declaration_text(d, header_text(d));
    string out = header_text(d) + " {\n";
    out += snippets(d.inserts.start, "    ");
    string access = d.kind == Kind::Class ? "private" : "public";
    // Raw C++ or an expanded macro may have changed the current access level.
    if (!d.inserts.start.empty())
        access.clear();
    // A nested name cannot be forward-declared outside its enclosing class.
    for (const auto &m : d.members) {
        if (!record(m.kind) || std::any_of(d.members.begin(), d.members.end(), [&](const Decl &x) {
                return x.kind == Kind::Forward && x.name == m.name;
            }))
            continue;
        if (access != m.access) {
            access = m.access;
            out += access + ":\n";
        }
        out += "    " + spelling(m.kind) + " " + m.name + ";\n";
    }
    ProjectedSubject members;
    for (const auto &m : d.members) {
        if (m.kind == Kind::Skip) continue;
        auto &part = members.append(m).text;
        if (m.kind == Kind::Block) continue;
        if (access != m.access) {
            access = m.access;
            part += access + ":\n";
        }
        if (record(m.kind))
            part += "    " + type_text(m) + "\n";
        else
            part += declaration_text(m, function_text(m, false, "    "), "    ") + "\n";
        if (m.parent_block || !m.wrap.after.empty() || !m.inserts.after.empty() || m.kind == Kind::Macro)
            access.clear();
    }
    out += members.contents();
    out += snippets(d.inserts.end, "    ") + "};";
    return declaration_text(d, out);
}


} // namespace covac

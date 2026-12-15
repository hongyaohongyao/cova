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

string function_text(const Decl &d, bool implementation, const string &indent) {
    const auto &text = implementation ? d.impl : d.header;
    const bool body_in_cpp = !d.impl.empty();
    if (d.body_offset == string::npos || implementation != body_in_cpp ||
        (d.inserts.start.empty() && d.inserts.end.empty()))
        return text;

    const auto inner = indent + "    ";
    string out = text.substr(0, d.body_offset + 1) + "\n" + snippets(d.inserts.start, inner);
    // Re-indent one-line bodies without touching internal whitespace or
    // multiline raw literals. Keep the last newline even after a // comment.
    const auto body = text.substr(d.body_offset + 1, text.size() - d.body_offset - 2);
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
    auto &node = parent.append(s, true);
    for (const auto &m : s.members)
        project_definition(node, m, ns);
    if (s.impl.empty()) return;
    const bool qualified = s.kind == Kind::Function || s.kind == Kind::Method;
    node.text = namespace_block(qualified ? Name{} : ns, line_directive(s) + function_text(s, true)) + "\n";
}

string type_text(const Decl &d) {
    if (!record(d.kind))
        return declaration_text(d, d.header);
    string out = d.header + " {\n";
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

#include "project.hpp"

#include <algorithm>
#include <cerrno>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <fstream>
#include <set>
#include <sstream>
#include <stdexcept>
#include <system_error>
#include <utility>

#ifdef _WIN32
#include <process.h>
#else
#include <spawn.h>
#include <sys/wait.h>
#include <sys/stat.h>
#include <unistd.h>
extern char** environ;
#endif

namespace covac {
namespace {
namespace fs = std::filesystem;
using std::string;

// Execute directly so that paths and C++ metadata are never shell commands.
#ifdef _WIN32
std::wstring quoted_arg(const std::wstring& arg) {
    std::wstring out = L"\"";
    size_t slashes = 0;
    for (wchar_t ch : arg) {
        if (ch == L'\\') {
            ++slashes;
            continue;
        }
        out.append(ch == L'"' ? 2 * slashes + 1 : slashes, L'\\');
        slashes = 0;
        out += ch;
    }
    out.append(2 * slashes, L'\\');
    return out + L"\"";
}
#endif

void execute(std::vector<string> args, const string& stage) {
#ifdef _WIN32
    const std::wstring program = fs::path(args.front()).wstring();
    std::vector<std::wstring> storage;
    for (const auto& arg : args) storage.push_back(quoted_arg(fs::path(arg).wstring()));
    std::vector<const wchar_t*> argv;
    for (const auto& arg : storage) argv.push_back(arg.c_str());
    argv.push_back(nullptr);
    const auto code = _wspawnvp(_P_WAIT, program.c_str(), argv.data());
    if (code == -1) throw std::system_error(errno, std::generic_category(), stage);
#else
    std::vector<char*> argv;
    for (auto& arg : args) argv.push_back(arg.data());
    argv.push_back(nullptr);
    pid_t child;
    const int err = posix_spawnp(&child, argv[0], nullptr, nullptr, argv.data(), environ);
    if (err) throw std::system_error(err, std::generic_category(), stage + " (" + args[0] + ")");
    int status;
    while (waitpid(child, &status, 0) < 0) {
        if (errno != EINTR) throw std::system_error(errno, std::generic_category(), stage);
    }
    if (!WIFEXITED(status)) throw std::runtime_error(stage + " terminated abnormally");
    const int code = WEXITSTATUS(status);
#endif
    if (code != 0) throw std::runtime_error(stage + " failed (exit " + std::to_string(code) + ")");
}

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
            if (base.is_partial) out << "          node.bases.back().isPartial = true;\n";
        }
    } else {
        assign("owner", owner);
        assign("access", d.access);
        auto emit_type = [&](const char* target, const TypeSpec& type) {
            if (type.spelling.empty()) return;
            out << "          " << target << " = ::cova::TypeRef(" << literal(type.spelling)
                << ", " << literal(type.name) << ", " << literal(type.qualified) << ");\n";
            if (type.object.is_const) out << "          " << target << ".isConst = true;\n";
            if (type.object.is_volatile) out << "          " << target << ".isVolatile = true;\n";
            for (const auto& pointer : type.pointers)
                out << "          " << target << ".pointers.emplace_back("
                    << (pointer.is_const ? "true" : "false") << ", "
                    << (pointer.is_volatile ? "true" : "false") << ");\n";
            if (type.reference == TypeSpec::Ref::lvalue)
                out << "          " << target << ".isLValueReference = true;\n";
            if (type.reference == TypeSpec::Ref::rvalue)
                out << "          " << target << ".isRValueReference = true;\n";
            for (const auto& bound : type.array_dimensions)
                out << "          " << target << ".arrayDimensions.emplace_back(" << literal(bound) << ");\n";
            if (type.is_partial) out << "          " << target << ".isPartial = true;\n";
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
    out << "        cova::Snapshot project;\n";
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

struct Program {
    string main;
    std::vector<string> extra_sources;
};

// The SDK identifies processors in source order. Keep the native definitions
// dependency-ordered without changing which processor runs first.
string host_source(const Project& host) {
    std::ostringstream out;
    std::set<string> headers;
    for (const auto& u : host.units)
        for (const auto& line : u.includes)
            if (headers.insert(line).second) out << line << '\n';
    auto emit = [&](const Decl& d, const string& text) {
        if (text.empty()) return;
        std::ostringstream prefix;
        source_line(prefix, d.origin());
        out << namespace_block(d.ns, prefix.str() + text);
    };
    std::map<string, vector<size_t>> symbols;
    for (size_t i = 0; i < host.decls.size(); ++i) {
        const auto& d = host.decls[i];
        if (record(d.kind)) emit(d, spelling(d.kind) + " " + d.name + ";");
        if (!d.name.empty()) symbols[d.name].push_back(i);
    }
    // Emit declarations before their uses, including aliases and helpers
    // from later files. Registration keeps the original declaration order.
    vector<bool> visited(host.decls.size());
    auto define = [&](auto&& self, size_t i) -> void {
        if (visited[i]) return;
        visited[i] = true;
        const auto& d = host.decls[i];
        for (const auto& use : d.uses) {
            const auto& word=use.qualified.leaf();
            auto found = symbols.find(word);
            if (found == symbols.end() || word == d.name) continue;
            for (auto dep : found->second) self(self, dep);
        }
        if (d.kind == Kind::Function && !d.impl.empty())
            emit(d, "inline " + d.header);
        else if (d.kind == Kind::Local && d.header.empty())
            emit(d, d.impl);
        else
            emit(d, d.header);
    };
    for (size_t i = 0; i < host.decls.size(); ++i) define(define, i);
    // Helper bodies are shared by the legacy wrapper translation units.
    for (const auto& d : host.decls) {
        if (!d.impl.empty() && !d.header.empty())
            emit(d, d.kind == Kind::Local ? d.impl : "inline " + d.impl);
    }
    return out.str();
}

Program processor_source(const Project& project, const std::vector<fs::path>& processors) {
    const auto& registry = project.registry;
    Program program;
    std::ostringstream out;
    out << "#include <annotation.hpp>\n#include <detail/builtins.hpp>\n#include <fstream>\n" << registry.source;

    // Each legacy processor has a private process() in its own translation unit.
    // Only the named bridges have external linkage. A single processor can use
    // the driver's translation unit directly and reuse the host binary cache.
    if (!processors.empty()) {
        const auto definitions = out.str();
        for (size_t i = 0; i < processors.size(); ++i) {
            const auto path = processors[i].generic_string();
            if (path.find_first_of("\"\n\r") != string::npos)
                error(path, "invalid processor include path");
            const auto bridge = "void covac_process_" + std::to_string(i) + "(cova::Context& ctx)";
            const auto wrapper = "\nstatic void process(cova::Context&);\n#include \"" + path +
                                 "\"\n" + bridge + " { ::cova::detail::invokeProcessor<"
                                 "::cova::detail::FunctionProcessor<&::process>>(ctx); }\n";
            if (processors.size() == 1) {
                out << wrapper;
            } else {
                out << bridge << ";\n";
                program.extra_sources.push_back(definitions + wrapper);
            }
        }
    }

    // Output uses lengths, not delimiters in the emitted source. Standard
    // output remains free for a user's logging, including multiline text.
    out << R"HOST(
#line 1 "cova-processor-dispatch"
static void covac_write(const cova::Context& ctx, std::ostream& output) {
    output << ctx.patches().size() << '\n';
    for (const auto& patch : ctx.patches()) {
        const auto kind = patch.kind;
        const auto& owner = patch.target;
        const auto& code = patch.code;
        output << kind << ' ' << owner.size() << ' ' << code.size() << '\n';
        output << owner << code;
    }
}

int main(int argc, char** argv) {
    if (argc != 2) return 2;
    const char* current = "starting processor runner";
    try {
        std::ofstream output;
        output.exceptions(std::ios::badbit | std::ios::failbit);
        output.open(argv[1], std::ios::binary);
)HOST";
    emit_snapshot(out, project);
    out << "        project.loadSyntax(std::string(argv[1]) + \".cst\", " << project.syntax_snapshots.size() << ");\n";
    auto invoke = [&](const string& label, const string& entry) {
        out << "        current = " << literal(label) << ";\n"
            << "        { cova::Context ctx(current, project);\n"
            << "          " << entry << "(ctx);\n"
            << "          covac_write(ctx, output); }\n";
    };
    invoke("Cova builtins", "::cova::detail::invokeBuiltins");
    for (const auto& proc : registry.processors)
        invoke(proc.label(), "::cova::detail::invokeProcessor<::" + proc.key + ">");
    for (size_t i = 0; i < processors.size(); ++i)
        invoke(processors[i].generic_string(), "covac_process_" + std::to_string(i));
    out << R"HOST(
#line 1 "cova-processor-exit"
        output.close();
    } catch (const std::exception& e) {
        std::cerr << current << ": " << e.what() << '\n';
        return 1;
    } catch (...) {
        std::cerr << current << ": non-standard exception\n";
        return 1;
    }
}
)HOST";
    program.main = out.str();
    return program;
}

#ifndef _WIN32
// The cache is local to a private build tree. It never authorizes execution:
// The caller checks the trusted-code opt-in before registration or execution.
bool private_file(const fs::path& p, bool directory = false) {
    struct stat st{};
    return ::lstat(p.c_str(), &st) == 0 && st.st_uid == ::geteuid() && (st.st_mode & 0022) == 0 &&
           (directory ? S_ISDIR(st.st_mode) : (S_ISREG(st.st_mode) && st.st_nlink == 1));
}

string contents(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    std::ostringstream buf;
    buf << in.rdbuf();
    return in.bad() ? string{} : buf.str();
}

// GCC/Clang -MD -MT runner emits a single make rule. Accept only escapes we
// understand. A missing, incomplete or unfamiliar dependency list is a miss.
std::vector<fs::path> dependencies(const string& dep) {
    if (!dep.starts_with("runner: ") || dep.back() != '\n') return {};
    std::vector<fs::path> files;
    string word;
    for (size_t i = 8; i < dep.size(); ++i) {
        char c = dep[i];
        if (c == '\\') {
            if (++i >= dep.size() - 1) return {};
            c = dep[i];
            if (c == ' ' || c == '#' || c == '\t') {
                word += c;
                continue;
            }
            if (c != '\n') return {};
            c = ' ';
        }
        if (c == '\n' && i != dep.size() - 1) return {};
        if (c == ':' || c == '#' || c == '$' || c == '\r' || c == '\0') return {};
        if (c == ' ' || c == '\t' || c == '\n') {
            if (!word.empty()) files.emplace_back(word);
            word.clear();
        } else {
            word += c;
        }
    }
    return files;
}

// Record host arguments, compiler, artifact identity and header metadata.
// ctime catches in-place edits even when a header's old mtime is restored.
string fingerprint(const fs::path& dir, const fs::path& sdk, const std::vector<string>& args) {
    if (!private_file(dir, true) || !private_file(dir / "runner.cpp") || !private_file(dir / "runner") ||
        !private_file(dir / "runner.d"))
        return {};
    std::ostringstream out;
    auto stamp = [&](const fs::path& p) {
        struct stat st{};
        if (::stat(p.c_str(), &st) != 0 || !S_ISREG(st.st_mode)) return false;
        out << p.string() << '\0' << st.st_dev << ':' << st.st_ino << ':' << st.st_size << ':'
            << st.st_ctime << ':';
#ifdef __APPLE__
        out << st.st_ctimespec.tv_nsec;
#else
        out << st.st_ctim.tv_nsec;
#endif
        out << '\n';
        return true;
    };
    out << "Cova host runner v1\n" << fs::current_path().string() << '\0';
    for (const auto& a : args) out << a << '\0';
    for (auto key : {"PATH", "CPATH", "CPLUS_INCLUDE_PATH", "GCC_EXEC_PREFIX", "COMPILER_PATH",
                     "SDKROOT", "LIBRARY_PATH", "SOURCE_DATE_EPOCH"}) {
        if (auto value = std::getenv(key)) out << key << '=' << value << '\0';
    }

    fs::path compiler(args.front());
    if (!compiler.has_parent_path()) {
        const auto path = std::getenv("PATH");
        if (!path) return {};
        std::istringstream dirs(path);
        string folder;
        while (std::getline(dirs, folder, ':')) {
            fs::path candidate = fs::path(folder) / compiler;
            if (::access(candidate.c_str(), X_OK) == 0) {
                compiler = fs::absolute(candidate);
                break;
            }
        }
        if (!compiler.is_absolute()) return {};
    }
    if (!stamp(compiler) || !stamp(dir / "runner") || !stamp(dir / "runner.d")) return {};
    const auto header = fs::absolute(sdk / "annotation.hpp").lexically_normal();
    bool have_source = false, have_sdk = false;
    for (const auto& p : dependencies(contents(dir / "runner.d"))) {
        if (!stamp(p)) return {};
        have_source |= p.lexically_normal() == (dir / "runner.cpp").lexically_normal();
        have_sdk |= p.lexically_normal() == header;
    }
    if (!have_source || !have_sdk) return {};
    return out.str();
}
#endif

std::vector<std::vector<Patch>> read_patches(const fs::path& path, size_t calls) {
    std::ifstream input(path, std::ios::binary);
    const auto size = fs::file_size(path);
    std::vector<std::vector<Patch>> groups(calls);
    auto invalid = [] { throw std::runtime_error("invalid annotation runner output"); };
    for (auto& group : groups) {
        size_t count;
        if (!(input >> count) || input.get() != '\n' || count > size) invalid();
        while (count--) {
            size_t n, m;
            char kind;
            if (!(input >> kind >> n >> m) || (kind != 'M' && kind != 'D' && kind != 'U' && kind != 'I' && kind != 'H' && kind != 'P' && kind != 'A' && kind != 'B') ||
                input.get() != '\n' || n > size || m > size - n)
                invalid();
            Patch p{string(n, '\0'), string(m, '\0'), kind};
            if (!input.read(p.owner.data(), n) || !input.read(p.code.data(), m)) invalid();
            group.push_back(std::move(p));
        }
    }
    if (input.peek() != EOF) invalid();
    return groups;
}

fs::path run_host(const Program& program, const fs::path& work, const fs::path& sdk,
                  const string& cxx, const string& standard, const std::vector<fs::path>& includes,
                  const string& output_name = "patches.dat", const std::vector<string>* syntax = nullptr) {
    if (!fs::is_regular_file(sdk / "annotation.hpp"))
        throw std::runtime_error("missing annotation SDK under " + sdk.string());
    const auto directory = fs::absolute(work);
#ifdef _WIN32
    fs::create_directories(directory);
#else
    fs::create_directories(directory.parent_path());
    if (::mkdir(directory.c_str(), 0700) != 0 && errno != EEXIST)
        throw std::system_error(errno, std::generic_category(), "creating runner directory");
    if (!private_file(directory, true))
        throw std::runtime_error("expected a private, owner-writable runner directory: " +
                                 directory.string());
#endif
    const auto cpp = directory / "runner.cpp";
#ifdef _WIN32
    const auto exe = directory / "runner.exe";
#else
    const auto exe = directory / "runner";
#endif
    const auto output = directory / output_name;

    auto driver = fs::path(cxx).stem().string();
    std::transform(driver.begin(), driver.end(), driver.begin(),
                   [](unsigned char c) { return char(std::tolower(c)); });
    const bool msvc = driver == "cl" || driver == "clang-cl";
    std::vector<string> args{cxx};
    if (msvc) {
        // The cl-style /std switches start at C++14.
        const auto dialect = standard == "11" ? "14" : standard;
        args.insert(args.end(), {"/nologo", "/std:c++" + dialect, "/EHsc", "/utf-8", "/bigobj",
                                 "/Fo" + directory.string() + "\\", "/Fe" + exe.string()});
    } else {
        args.insert(args.end(), {"-std=c++" + standard, "-o", exe.string()});
    }
    const string prefix = msvc ? "/I" : "-I";
    args.push_back(prefix + fs::absolute(sdk).string());
    for (const auto& dir : includes) args.push_back(prefix + fs::absolute(dir).string());
    args.push_back(cpp.string());
    for (size_t i = 0; i < program.extra_sources.size(); ++i) {
        const auto wrapper = directory / ("processor" + std::to_string(i) + ".cpp");
        fs::remove(wrapper);
        std::ofstream file;
        file.exceptions(std::ios::failbit | std::ios::badbit);
        file.open(wrapper, std::ios::binary);
        file << program.extra_sources[i];
        file.close();
        args.push_back(wrapper.string());
    }

    bool rebuild = true;
#ifndef _WIN32
    const auto dep = directory / "runner.d";
    const auto manifest = directory / "runner.stamp";
    if (!msvc && program.extra_sources.empty()) {
        args.insert(args.end(), {"-MD", "-MF", dep.string(), "-MT", "runner"});
        if (private_file(manifest) && private_file(cpp) && contents(cpp) == program.main) {
            const auto key = fingerprint(directory, sdk, args);
            rebuild = key.empty() || contents(manifest) != key;
        }
    }
#endif
    if (rebuild) {
#ifndef _WIN32
        fs::remove(manifest);
        fs::remove(dep);
#endif
        fs::remove(exe);
        fs::remove(cpp);
        std::ofstream file;
        file.exceptions(std::ios::failbit | std::ios::badbit);
        file.open(cpp, std::ios::binary);
        file << program.main;
        file.close();
        execute(args, "compiling host annotation runner");
#ifndef _WIN32
        const auto key = fingerprint(directory, sdk, args);
        if (!key.empty()) std::ofstream(manifest, std::ios::binary) << key;
#endif
    } else {
        std::cout << "Reused host annotation runner\n";
    }
    if (syntax) {
        std::ofstream sidecar;
        sidecar.exceptions(std::ios::failbit | std::ios::badbit);
        sidecar.open(output.string() + ".cst", std::ios::binary);
        for (const auto& tree : *syntax) sidecar.write(tree.data(), tree.size());
    }
    fs::remove(output);
    execute({exe.string(), output.string()}, "executing host annotation runner");
    return output;
}
} // namespace

HostRegistry register_host(const Project& host, const Options& opt, const vector<fs::path>& includes) {
    HostRegistry registry;
    registry.source = host_source(host);
    vector<const Decl*> candidates;
    std::ostringstream out;
    out << "#include <annotation.hpp>\n#include <fstream>\n" << registry.source
        << R"HOST(
#line 1 "cova-registration"
int main(int argc, char** argv) {
    if (argc != 2) return 2;
    std::ofstream output(argv[1], std::ios::binary);
)HOST";
    for (const auto& d : host.decls) {
        if (!record(d.kind)) continue;
        candidates.push_back(&d);
        source_line(out, d.origin());
        out << "    output.put(::cova::detail::registerType<::" << d.key() << ">() ? '1' : '0');\n";
    }
    out << "    output.close();\n    return output ? 0 : 1;\n}\n";
    auto path = run_host({out.str(), {}}, opt.out / "host" / "registry", opt.sdk, opt.host,
                         opt.host_std, includes, "processors.dat");
    const auto flags = read_file(path);
    if (flags.size() != candidates.size()) error(path.string(), "invalid SDK registration count");
    for (size_t i = 0; i < candidates.size(); ++i) {
        const auto& d = *candidates[i];
        if (flags[i] == '1') registry.processors.push_back({d.key(), d.origin()});
        else if (flags[i] != '0') error(d.origin(), "invalid processor registration result");
    }
    return registry;
}

std::vector<std::vector<Patch>> run_processors(const Project& project, const Options& opt,
                                               const std::vector<fs::path>& includes) {
    const auto& registry = project.registry;
    auto path = run_host(processor_source(project, opt.processors),
                         opt.out / "host" / "processors", opt.sdk, opt.host, opt.host_std, includes, "patches.dat", &project.syntax_snapshots);
    return read_patches(path, 1 + registry.processors.size() + opt.processors.size());
}
} // namespace covac

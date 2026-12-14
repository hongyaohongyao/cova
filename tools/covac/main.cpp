#include "project.hpp"

#include <algorithm>
#include <fstream>
#include <iostream>
#include <sstream>
#include <utility>

namespace covac {
string read_file(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) error(path.string(), "failed to open file");
    std::ostringstream s;
    s << in.rdbuf();
    if (in.bad()) error(path.string(), "failed to read file");
    return s.str();
}

namespace {
fs::path directory(const fs::path& path) {
    auto dir = fs::weakly_canonical(fs::absolute(path));
    if (!dir.has_filename() && dir != dir.root_path()) dir = dir.parent_path();
    if (!fs::is_directory(dir)) error(dir.string(), "expected a source directory");
    return dir;
}

vector<fs::path> sources(const fs::path& root, const fs::path& out, const fs::path& skip = {},
                         const string& extension = ".cova") {
    vector<fs::path> paths;
    for (auto it = fs::recursive_directory_iterator(root); it != fs::recursive_directory_iterator(); ++it) {
        if (it->path() == out || it->path() == skip) {
            it.disable_recursion_pending();
            continue;
        }
        if (it->is_regular_file() && it->path().extension() == extension) paths.push_back(it->path());
    }
    std::sort(paths.begin(), paths.end());
    return paths;
}

// CMake supplies the exact files it tracks. The standalone CLI discovers
// the same layout when no build-system manifest is present.
vector<fs::path> host_files(const fs::path& root, const fs::path& list, Options& opt) {
    opt.processor_root = root / "processors";
    if (list.empty()) {
        if (fs::is_directory(opt.processor_root))
            opt.processors = sources(opt.processor_root, opt.out, opt.root, ".cpp");
        return sources(root, opt.out, opt.root);
    }
    vector<fs::path> files;
    std::istringstream input(read_file(list));
    for (string line; std::getline(input, line);) {
        if (line.ends_with('\r')) line.pop_back();
        if (line.empty()) continue;
        fs::path path = fs::weakly_canonical(root / line);
        const bool legacy = path.extension() == ".cpp";
        auto rel = path.lexically_relative(legacy ? opt.processor_root : root);
        if (rel.empty() || *rel.begin() == ".." || (!legacy && path.extension() != ".cova"))
            error(list.string(), "invalid annotation input: " + line);
        (legacy ? opt.processors : files).push_back(std::move(path));
    }
    std::sort(files.begin(), files.end());
    std::sort(opt.processors.begin(), opt.processors.end());
    return files;
}

string source_text(const fs::path& path) {
    string code = read_file(path);
    if (code.starts_with("\xef\xbb\xbf")) code.erase(0, 3);
    return code;
}

} // namespace

void usage() {
    std::cout << R"(Cova 2.0.0-dev - C++ source generator
Usage: covac transpile <project, src, or src/cova> -o <output-directory> [options]
  Project layout: src/cpp (native), src/cova (business), src/annotation (host).
  src/annotation/**/*.cova: processors and C++ helpers.
  Legacy src/annotation/processors/**/*.cpp: one void process(cova::Context&) per file.
  --fixed-cpp-outputs    Reserve one source per unit for static build graphs
  --processor-bundles    Also emit compilation entries for legacy .cpp processors
  --named-bundle         Emit a CMake compilation entry for named processor outputs
  --annotation-root DIR  Override the directory of host-only annotation definitions
  --annotation-list FILE  Use newline-separated host source paths from the build system
  --annotation-include DIR  Extra host-only header directory, repeatable
  Include paths are relative to the language roots.
  --allow-annotations    Run trusted native C++ processors on this host
  --sdk <path>           SDK include root containing annotation.hpp
  --host-cxx <path>      Host C++ compiler executable, without arguments
  --host-std <11|14|17|20>  C++ standard for annotation tools only (default 14)
  -I <path>              Extra host include directory, repeatable
  --version              Show active parser and version
C++ include search root: <output-directory>/include
)";
}
int start(int argc, char** argv) {
    if (argc < 2 || string(argv[1]) == "--help" || string(argv[1]) == "-h") {
        usage();
        return argc < 2 ? 2 : 0;
    }
    if (string(argv[1]) == "--version") {
        std::cout << "covac 2.0.0-dev / parser: Tree-sitter" << '\n';
        return 0;
    }
    if (string(argv[1]) != "transpile" || argc < 5) {
        usage();
        return 2;
    }
    Options opt;
    opt.root = directory(argv[2]);
    fs::path annotations, annotation_list;
    // Only the Cova tree determines the generated public header names.
    const auto input = opt.root;
    if (fs::is_directory(input / "src/cova"))
        opt.root = input / "src/cova";
    else if (input.filename() == "src" && fs::is_directory(input / "cova"))
        opt.root = input / "cova";
    if (opt.root.filename() == "cova" && fs::is_directory(opt.root.parent_path() / "cpp"))
        opt.includes.push_back(opt.root.parent_path() / "cpp");
    if (opt.root.filename() == "cova" && fs::is_directory(opt.root.parent_path() / "annotation"))
        annotations = directory(opt.root.parent_path() / "annotation");
    opt.includes.push_back(opt.root);
#ifdef _WIN32
    opt.host = "cl";
#endif
    auto base = fs::absolute(argv[0]).parent_path();
    for (auto sdk : {base / "../sdk", base / "../share/cova/sdk", fs::current_path() / "sdk"})
        if (fs::exists(sdk / "annotation.hpp")) {
            opt.sdk = fs::weakly_canonical(sdk);
            break;
        }
    for (int i = 3; i < argc; ++i) {
        string a = argv[i];
        auto next = [&]() {
            if (++i >= argc) error(a, "missing option value");
            return string(argv[i]);
        };
        if (a == "--allow-annotations")
            opt.allow_annotations = true;
        else if (a == "--fixed-cpp-outputs")
            opt.fixed_cpp_outputs = true;
        else if (a == "--processor-bundles")
            opt.processor_bundles = true;
        else if (a == "--named-bundle")
            opt.named_bundle = true;
        else if (a == "--annotation-root")
            annotations = directory(next());
        else if (a == "--annotation-list")
            annotation_list = fs::absolute(next());
        else if (a == "--annotation-include")
            opt.annotation_includes.push_back(directory(next()));
        else if (a == "--host-cxx")
            opt.host = next();
        else if (a == "--host-std") {
            opt.host_std = next();
            if (opt.host_std != "11" && opt.host_std != "14" && opt.host_std != "17" && opt.host_std != "20")
                error(a, "expected 11, 14, 17 or 20");
        } else if (a == "--sdk")
            opt.sdk = fs::absolute(next());
        else if (a == "-I")
            opt.includes.emplace_back(fs::absolute(next()));
        else if (a == "-o" || a == "--out")
            opt.out = fs::weakly_canonical(fs::absolute(next()));
        else
            error(a, "unknown option");
    }
    if (opt.out.empty() || opt.out == input || opt.out == opt.root || opt.out == opt.out.root_path())
        error("output", "choose a dedicated build directory with -o");
    if (!annotations.empty() && (annotations == opt.root || annotations == opt.out))
        error(annotations.string(), "use a separate annotation directory");
    if (!annotation_list.empty() && annotations.empty())
        error(annotation_list.string(), "--annotation-list requires an annotation directory");
    auto paths = sources(opt.root, opt.out, annotations);
    if (paths.empty()) error(opt.root.string(), "no .cova files found");
    Project p, host;
    if (!annotations.empty()) {
        opt.annotation_includes.insert(opt.annotation_includes.begin(), annotations);
        for (const auto& path : host_files(annotations, annotation_list, opt)) {
            host.units.emplace_back();
            const auto text = source_text(path);
            parse_source(host, host.units.size()-1, text, path.generic_string(), Input::host);
        }
    }
    for (const auto& path : paths) {
        const auto rel = path.lexically_relative(opt.root).replace_extension("").generic_string();
        if (rel.starts_with("detail/") || rel.ends_with(".fwd") ||
            rel.find_first_of("\n\r<>\"\\") != string::npos)
            error(rel, "invalid or reserved Cova include path");
        p.units.push_back({rel, {}, {}});
        const auto text = source_text(path);
        parse_source(p, p.units.size()-1, text, path.generic_string(), Input::business);
    }
    split_definitions(host);
    p.resolve_types();
    annotate(p, host, opt);
    split_definitions(p);
    generate(p, opt);
    return 0;
}
} // namespace covac

int main(int argc, char** argv) {
    try {
        return covac::start(argc, argv);
    } catch (const std::exception& e) {
        std::cerr << "covac: " << e.what() << '\n';
        return 1;
    }
}

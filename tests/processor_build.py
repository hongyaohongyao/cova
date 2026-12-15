"""Exercise processor discovery and incremental changes through a real CMake consumer."""
from pathlib import Path
import subprocess
import hashlib
import os
import sys
import tempfile


def main():
    cmake, generator, covac, cxx = sys.argv[1:]
    module = Path(__file__).resolve().parents[1] / "cmake" / "Cova.cmake"
    with tempfile.TemporaryDirectory(prefix="cova processors ") as tmp:
        root = Path(tmp)
        build = root / "build"
        out = build / "cova-gen" / "client"
        entry = out / "processor-units.cxx"
        dependency = out / "include" / "detail" / "cova.generated.hpp"
        configures = build / "configures.txt"
        ann = root / "src" / "annotation"
        procs = ann / "processors"
        main_file = root / "src" / "cpp" / "main.cpp"

        def put(file, data):
            file.parent.mkdir(exist_ok=True, parents=True)
            file.write_text(data + "\n", encoding="utf-8")

        def check(expected):
            subprocess.run([cmake, "--build", build, "--config", "Debug", "--parallel", "2"], check=True)
            exe = build / ("client.exe" if sys.platform == "win32" else "client")
            actual = subprocess.check_output([exe], text=True).strip()
            if actual != str(expected):
                raise RuntimeError(f"expected {expected}, got {actual}")

        put(root / "CMakeLists.txt", f"""cmake_minimum_required(VERSION 3.20)
project(ProcessorBuild LANGUAGES CXX)
file(APPEND "${{CMAKE_CURRENT_BINARY_DIR}}/configures.txt" "+")
include("{module.as_posix()}")
add_executable(client)
target_compile_features(client PRIVATE cxx_std_20)
set(SDK_LANG 14 CACHE STRING "Host SDK dialect")
cova_target_sources(client HOST_COVAC "{Path(covac).resolve().as_posix()}" HOST_STD "${{SDK_LANG}}" ALLOW_ANNOTATIONS)""")
        app = root / "src" / "cova" / "App.cova"
        put(app, "struct Test {};")
        original = '#include <iostream>\nint main() { std::cout << 0; }'
        put(main_file, original)
        subprocess.run([cmake, "-G", generator, "-S", root, "-B", build,
                        "-DCMAKE_CXX_COMPILER=" + cxx, "-DCMAKE_BUILD_TYPE=Debug"], check=True)
        check(0)
        assert not entry.exists()

        # The first processor, a nested path, two units and a private dependency.
        put(ann / "Base.hpp", """#pragma once
#include <annotation.hpp>
template<class T> struct Pass : cova::Processor<T> {};""")
        helpers = '#include <Base.hpp>\nstruct Helper { Helper() = delete; };'
        rules_file = ann / "Rules.cpp"
        put(rules_file, helpers)
        put(app, "#Value(x = 7) struct Test {};")
        put(ann / "Offset.hpp", "constexpr int offset = 3;")
        proc = procs / "math" / "Generate.cpp"
        proc_text = """#include <Offset.hpp>
void process(cova::Context& ctx) {
    int value = 0;
    for (const auto& c : ctx.classes("Value")) value += c.annotation("Value").get<int>("x");
    ctx.addUnit("Answer", "int answer() { return " + std::to_string(value + offset) + "; }");
    ctx.addUnit("Extra", "int extra() { return 5; }");
}"""
        put(proc, proc_text)
        put(main_file, """#include <iostream>
#include <Answer.hpp>
#include <Extra.hpp>
#if __has_include(<Offset.hpp>)
#error private host header leaked
#endif
int main() { std::cout << answer() + extra(); }""")
        check(15)
        assert (out / "processor-units/math/Generate.cpp").is_file()
        listed = out.with_suffix(".annotation-files").read_text(encoding="utf-8").splitlines()
        assert set(map(Path, listed)) == {rules_file, proc}, listed
        empty_entry = entry.read_bytes()
        assert b"#include" not in empty_entry
        unchanged = (out / "include" / "Answer.hpp").stat().st_mtime_ns
        put(ann / "Offset.hpp", "constexpr int offset = 5;")
        check(17)
        plugin = out / "compiler/build" / ("processors.dll" if sys.platform == "win32" else "processors.so")
        def digest(path):
            return hashlib.sha256(Path(path).read_bytes()).hexdigest()
        linked = digest(plugin)
        compiler = digest(covac)
        previous = proc.stat()
        os.utime(proc, (previous.st_atime, previous.st_mtime + 20))
        check(17)
        assert digest(plugin) == linked
        put(app, "#Value(x = 20) struct Test {};")
        check(30)
        assert digest(plugin) == linked
        put(proc, proc_text.replace("value + offset", "value - offset"))
        os.utime(proc, ns=(previous.st_atime_ns, previous.st_mtime_ns))
        check(20)
        assert digest(plugin) != linked and digest(covac) == compiler
        assert (out / "include" / "Answer.hpp").stat().st_mtime_ns == unchanged
        # A generated header-only change must reach existing consumers in one build.
        inline = proc_text.replace("int extra()", "constexpr int extra()")
        put(proc, inline)
        check(30)
        put(proc, inline.replace("return 5;", "return 6;"))
        check(31)
        # Delete just one output. Then delete the processor and all remaining outputs.
        put(proc, proc_text.replace('    ctx.addUnit("Extra", "int extra() { return 5; }");', ''))
        put(main_file, """#include <iostream>
#include <Answer.hpp>
int main() { std::cout << answer(); }""")
        check(25)
        assert not (out / "src" / "Extra.cpp").exists()
        proc.unlink()
        put(main_file, original)
        check(0)
        for path in ("processor-units/math/Generate.cpp", "include/Answer.hpp", "src/Answer.cpp"):
            assert not (out / path).exists(), path
        assert entry.read_bytes() == empty_entry and dependency.is_file()

        # Add two processor types to an existing host file. Its file name
        # stays the same, so all three edits must work without reconfiguration.
        configured = configures.read_bytes()
        rules = helpers + """
struct One : Pass<One> {
    void process(cova::Context& ctx) override {
        ctx.addUnit("First", "int first() { return 3; }");
    }
};
class Two : public Pass<Two> {
public:
    void process(cova::Context& ctx) override {
        ctx.addUnit("Second", "int second() { return 4; }");
    }
};"""
        put(rules_file, rules)
        put(main_file, """#include <iostream>
#include <First.hpp>
#include <Second.hpp>
int main() { std::cout << first() + second(); }""")
        check(7)
        assert entry.read_bytes() != empty_entry
        put(rules_file, rules.replace("return 4;", "return 10;"))
        check(13)
        put(rules_file, helpers)
        put(main_file, original)
        check(0)
        assert configures.read_bytes() == configured
        assert entry.read_bytes() == empty_entry and dependency.is_file()
        for unit in ("First", "Second"):
            for path in (f"include/{unit}.hpp", f"include/{unit}.fwd.hpp", f"src/{unit}.cpp"):
                assert not (out / path).exists(), path

        # Changing only HOST_STD must invalidate the host tools, leaving the
        # same C++20 business target and its public headers in place.
        put(app, "struct Test {};")
        put(ann / "Dialect.hpp", """#ifdef _MSVC_LANG
constexpr long dialect = _MSVC_LANG;
#else
constexpr long dialect = __cplusplus;
#endif""")
        put(rules_file, """#include <Dialect.hpp>
struct Stamp : cova::Processor<Stamp> {
    void process(cova::Context& ctx) override {
        const int version = dialect >= 201703L ? 17 : dialect >= 201402L ? 14 : 11;
        ctx.addUnit("Standard", "int standard() { return " + std::to_string(version) + "; }");
    }
};""")
        put(main_file, """#include <Standard.hpp>
#include <iostream>
int main() { std::cout << standard(); }""")
        check(14)
        subprocess.run([cmake, "-S", root, "-B", build, "-DSDK_LANG=17"], check=True)
        check(17)
        subprocess.run([cmake, "-S", root, "-B", build, "-DSDK_LANG=11"], check=True)
        check(14 if Path(cxx).stem.lower() in ("cl", "clang-cl") else 11)
        put(main_file, original)

        # Only private headers remain. The last host .cpp disappeared.
        rules_file.unlink()
        put(app, "struct Test {};")
        check(0)
        assert not entry.exists() and not dependency.exists()


if __name__ == "__main__":
    main()

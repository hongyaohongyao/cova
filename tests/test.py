"""Run with python3 tests/test.py ./build/covac [g++|clang++|cl]."""
import os
import re
import shutil
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

from derived_cases import DerivedCases

ROOT = Path(__file__).resolve().parents[1]
COVAC = Path(sys.argv[1]).resolve() if len(sys.argv) > 1 else ROOT / "build" / "covac"
CXX = sys.argv[2] if len(sys.argv) > 2 else os.environ.get("CXX", "c++")
MS_DRIVER = Path(CXX).stem.lower() in ("cl", "clang-cl")


class Integration(DerivedCases, unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory(prefix="cova integration ")
        self.addCleanup(temp.cleanup)
        self.tmp = Path(temp.name)
        self.project = self.tmp / "project"
        self.src = self.project / "src"
        self.cova = self.src / "cova"
        self.cpp = self.src / "cpp"
        self.annotation = self.src / "annotation"  # Optional, created only by tests that use it.
        self.cova.mkdir(parents=True)
        self.cpp.mkdir()
        self.out = self.tmp / "generated"

    def put(self, rel, text, root=None):
        path = (root or (self.cova if rel.endswith(".cova") else self.cpp)) / rel
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(text, encoding="utf-8")

    def command(self, args, error=None):
        p = subprocess.run(args, cwd=self.tmp, stdout=subprocess.PIPE,
                           stderr=subprocess.STDOUT, text=True, errors="replace", timeout=90)
        if error:
            self.assertGreater(p.returncode, 0, p.stdout)
            self.assertRegex(p.stdout.lower(), error)
        elif p.returncode:
            self.fail(f"{args!r}\n{p.stdout}")
        return p.stdout.strip()

    def generate(self, *extra, src=None, error=None):
        return self.command([sys.executable, ROOT / "tests/host_build.py", COVAC, "transpile", src or self.project, "-o", self.out,
                             "--sdk", ROOT / "tools/covac/processor", "--host-cxx", CXX, *extra], error)

    def build_run(self, native=None, *, standard=20):
        native = native or self.cpp
        files = sorted((self.out / "src").rglob("*.cpp")) + sorted(native.glob("*.cpp"))
        # Avoid relinking a just-executed Windows image during multi-standard tests.
        self.build_id = getattr(self, "build_id", 0) + 1
        exe = self.tmp / f"sample-{standard}-{self.build_id}.exe"
        includes = [self.out / "include", native]
        if MS_DRIVER:
            args = ["/nologo", "/EHsc", f"/std:c++{max(14, standard)}", "/Fe:" + str(exe)]
            args += ["/I" + str(d) for d in includes]
            # cl otherwise overwrites e.g. Data.obj with view/Data.obj.
            if len({f.stem.lower() for f in files}) != len(files):
                objects = []
                for i, source in enumerate(files):
                    obj = self.tmp / f"unit_{i}.obj"
                    self.command([CXX, *args, "/c", "/Fo" + str(obj), source])
                    objects.append(obj)
                files = objects
        else:
            args = [f"-std=c++{standard}", "-o", exe, *["-I" + str(d) for d in includes]]
            if standard == 11:
                args.append("-pedantic-errors")
        self.command([CXX, *args, *files])
        return self.command([exe])

    def outputs(self):
        return {p.relative_to(self.out).as_posix(): p.stat().st_mtime_ns
                for folder in ("include", "src") for p in (self.out / folder).rglob("*")
                if p.is_file()}

    def test_annotated_using_and_typedef_as_independent_class_metadata(self):
        self.put("game/Aliases.cova", """namespace game {
            struct Player { int health = 5; };
            #Serializable(order = 1)
            #Serializable(order = 2)
            using Character = Player;
            #Callback
            using AttackFn = void (*)(Player&, int);
            #Serializable
            typedef Player Actor;
        }
        namespace other {
            #Callback
            using AttackFn = int (*)(int);
        }
        """)
        self.put("AliasInspector.cpp", """#include <annotation.hpp>
            struct InspectAliases : cova::Processor<InspectAliases> {
                void process(cova::Context& ctx) override {
                    const auto* original = ctx.findClass("game::Player");
                    const auto* alias = ctx.findClass("game::Character");
                    const auto* oldStyle = ctx.findClass("game::Actor");
                    const auto* callback = ctx.findClass("game::AttackFn");
                    const auto* other = ctx.findClass("other::AttackFn");
                    if (!original || !alias || !oldStyle || !callback || !other)
                        ctx.error("missing class or alias in snapshot");
                    if (original->kind != cova::ClassKind::Struct ||
                        alias->kind != cova::ClassKind::Alias ||
                        oldStyle->kind != cova::ClassKind::Alias ||
                        callback->kind != cova::ClassKind::Alias ||
                        other->kind != cova::ClassKind::Alias)
                        ctx.error("wrong declaration kind");
                    if (original->has("Serializable") || original->has("Callback"))
                        ctx.error("alias annotation leaked to underlying class");
                    if (alias->annotations("Serializable").begin() == alias->annotations("Serializable").end())
                        ctx.error("missing alias annotation");
                    int n = 0;
                    for (const auto& tag : alias->annotations("Serializable")) {
                        if (tag.get<int>("order") != ++n) ctx.error("wrong alias annotation order");
                    }
                    if (n != 2 || !oldStyle->has("Serializable") ||
                        !callback->has("Callback") || !other->has("Callback"))
                        ctx.error("alias annotation not collected");
                    if (!alias->fields.empty() || !alias->methods.empty() || !alias->bases.empty())
                        ctx.error("alias inherited fields");
                    if (alias->spelling().str().find("#Serializable(order = 1)") == std::string::npos ||
                        oldStyle->spelling().str().find("typedef Player Actor;") == std::string::npos ||
                        callback->spelling().str().find("void (*)(Player&, int)") == std::string::npos)
                        ctx.error("alias spelling is incomplete");
                    int count = 0;
                    for (const auto& cls : ctx.classes("Callback")) {
                        if (cls.kind != cova::ClassKind::Alias) ctx.error("not an alias");
                        ++count;
                    }
                    if (count != 2) ctx.error("alias namespace key collision");
                    // Both raw insertion and adding declarations can use an alias anchor.
                    ctx.insertCpp(alias->before(), "using AliasProbe = int;");
                    ctx.addDeclaration(alias->qualified, "int aliasCount() { return " + std::to_string(count) + "; }");
                }
            };""", self.annotation)
        self.put("main.cpp", """#include <game/Aliases.hpp>
            int main() {
                game::Character c;
                game::Actor a;
                game::AttackFn cb = nullptr;
                other::AttackFn otherCb = nullptr;
                return c.health != 5 || a.health != 5 || cb != nullptr ||
                       otherCb != nullptr || game::aliasCount() != 2;
            }
        """)
        self.generate("--allow-annotations", "--host-std", "11")
        detail = (self.out / "include/detail/game/Character.hpp").read_text()
        self.assertIn("using Character = Player;", detail)
        self.assertIn("using AliasProbe = int;", detail)
        self.assertNotIn("@Serializable", detail)
        self.build_run(standard=11)

    def test_only_type_aliases_can_be_annotated_not_using_directives(self):
        for text in ("#Flag using namespace game;", "#Flag using game::Player;"):
            with self.subTest(text=text):
                self.put("Input.cova", "namespace game { struct Player {}; } " + text)
                self.generate("--allow-annotations", error="annotation needs a subject")

    def test_spelling_views_from_source_buffer(self):
        self.put("Player.cova", """namespace game {
#Inspect
class Player {
private:
 int health = 5;
public:
 void run() { health++; }
};
}
""")
        self.put("Inspect.cpp", """#include <annotation.hpp>
struct Verify : cova::Processor<Verify> {
 void process(cova::Context& ctx) override {
  for (const auto& cls : ctx.classes("Inspect")) {
   const std::string c = cls.spelling().str();
   const std::string f = cls.fields.front().spelling().str();
   const std::string m = cls.methods.front().spelling().str();
   if (c.find("class Player") == std::string::npos ||
       c.find("health++") == std::string::npos ||
       f.find("int health = 5;") == std::string::npos ||
       m.find("health++") == std::string::npos)
     ctx.error("invalid declaration source span");
  }
 }
};""", self.annotation)
        self.generate("--allow-annotations", "--host-std", "11")

    def test_mixed_game(self):
        native = ROOT / "src" / "cpp"
        for standard, options in ((20, ()), (11, ("--host-std", "11"))):
            with self.subTest(app_standard=standard):
                self.generate("--allow-annotations", *options, src=ROOT)
                self.assertFalse(any("Getter" in path for path in self.outputs()))
                self.assertEqual(self.build_run(native, standard=standard),
                                 "Player HP: 93 | Enemy HP: 38 | Total: 131")

    def test_native_annotations_require_opt_in(self):
        self.generate(src=ROOT, error="--allow-annotations")
        self.assertFalse(any(self.out.rglob("*.exe")))

    def test_project_source_and_language_roots(self):
        self.put("Private.hpp", '#pragma once\ninline int hostValue() { return 9; }', self.annotation)
        self.put("generators/EntryPoint.cpp", """#include <Private.hpp>
            struct EmitEntry : cova::Processor<EmitEntry> {
                void process(cova::Context& ctx) override {
                    for (const auto& cls : ctx.classes("EntryPoint")) {
                        if (!cls.isStruct) ctx.error("expected a struct");
                        ctx.addDeclaration(cls.qualified,
                            "int entry() { return " + std::to_string(hostValue()) + "; }");
                    }
                }
            };
""", self.annotation)
        self.put("api/Entry.cova", "#EntryPoint struct Data {};")
        self.put("main.cpp", "#include <api/Entry.hpp>\nint main() { return entry() != 9; }")
        for directory in (self.project, self.src, self.cpp):
            (directory / "Ignore.cova").write_text("#error unexpected input", encoding="utf-8")
        for i, root in enumerate((self.project, self.src, self.cova)):
            with self.subTest(root=root):
                self.out = self.tmp / f"generated-{i}"
                self.generate("--allow-annotations", src=root)
                paths = self.outputs()
                self.assertIn("include/api/Entry.hpp", paths)
                self.assertIn("src/api/Entry.cpp", paths)
                self.assertFalse(any(p.startswith(("include/cova/", "include/cpp/"))
                                     or "Ignore" in p or "EntryPoint" in p for p in paths))
                self.build_run()

    def test_annotation_root_override(self):
        custom = self.project / "custom annotations"
        self.put("Bad.cpp", "#error default annotation root should not be scanned", self.annotation)
        self.put("Value.cpp", """struct ReadValue : cova::Processor<ReadValue> {
            void process(cova::Context& ctx) override {
                for (const auto& f : ctx.fields("Value"))
                    ctx.addMember(f.owner, "int read() const { return " + f.name + "; }");
            }
        };
""", custom)
        self.put("Config.cova", "struct Config { #Value int x = 42; };")
        self.put("main.cpp", "#include <Config.hpp>\nint main() { return Config{}.read() != 42; }")
        self.generate("--allow-annotations", "--annotation-root", custom)
        self.assertFalse(any("Value" in p for p in self.outputs()))
        self.build_run()

    def test_annotation_root_keeps_helpers_private(self):
        self.put("Tools.cpp", "struct Helper { Helper() = delete; };", self.annotation)
        self.put("App.cova", "struct App {};")
        output = self.generate("--allow-annotations")
        self.assertNotIn("processor(s)", output)
        self.assertFalse(any("Tools" in name or "Helper" in name for name in self.outputs()))

    def test_project_processor_can_rename_sdk_base(self):
        sdk = self.tmp / "alternate sdk"
        shutil.copytree(ROOT / "tools/covac/processor", sdk)
        for path in sdk.rglob("*.hpp"):
            header = path.read_text(encoding="utf-8")
            header = re.sub(r"\bProcessor\b", "TaskBase", header)
            path.write_text(header, encoding="utf-8")
        self.put("Rules.cpp", """struct Job : cova::TaskBase<Job> {
            void process(cova::Context& ctx) override {
                for (const auto& cls : ctx.classes("Tag")) {
                    auto n = cls.annotation("Tag").get<int>(0);
                    ctx.addMember(cls.qualified, "int number = " + std::to_string(n) + ";");
                }
            }
        };
""", self.annotation)
        self.put("Data.cova", "#Tag(42) struct Data {};")
        self.put("main.cpp", "#include <Data.hpp>\nint main() { return Data{}.number != 42; }")
        self.generate("--allow-annotations", "--sdk", sdk)
        self.build_run()

    def test_processor_dialect_rebuilds_linked_compiler(self):
        self.put("Standard.hpp", """#pragma once
            #ifdef _MSVC_LANG
            constexpr long language = _MSVC_LANG;
            #else
            constexpr long language = __cplusplus;
            #endif
            static_assert(language >= 201103L, "C++11 required");
            constexpr int standard = language >= 202002L ? 20 : language >= 201703L ? 17 :
                                     language >= 201402L ? 14 : 11;""",
                 self.annotation)
        self.put("Rules.cpp", """#include <Standard.hpp>
            namespace rules { namespace tags {
                constexpr int initial = 4;
                struct Check : cova::Processor<Check> {
                    void process(cova::Context& ctx) override {
                        for (const auto& cls : ctx.classes("rules::tags::Tag")) {
                            std::string names;
                            int digits = 0;
                            for (const auto& tag : cls.annotations("rules::tags::Tag")) {
                                names += tag.get<std::string>(0);
                                digits = 10 * digits + tag.get<int>("value", initial);
                            }
                            if (names != "ab" || digits != 47 ||
                                cls.annotation("rules::tags::Double").get<cova::Expression>(0).spelling != "8 * 2")
                                ctx.error("unexpected annotation arguments");
                            ctx.addMember(cls.qualified, "int version = " + std::to_string(standard) + ";");
                        }
                    }
                };
            }}
""", self.annotation)
        self.put("Data.cova", """#rules::tags::Tag("a") #rules::tags::Tag("b", value = 7)
            #rules::tags::Double(8 * 2) struct Data {};""")
        self.put("main.cpp", """#include <Data.hpp>
            #include <iostream>
            int main() { std::cout << Data{}.version; }""")
        # Keep both sources and the output directory fixed while changing just the host dialect.
        baseline = None
        for standard in (None, 17, 11, 20, 14):
            with self.subTest(host_standard=standard):
                options = () if standard is None else ("--host-std", str(standard))
                self.generate("--allow-annotations", *options)
                expected = standard or 14
                if standard == 11 and MS_DRIVER:
                    expected = 14  # MSVC's earliest /std switch is C++14.
                self.assertEqual(self.build_run(), str(expected))
                runner = (self.out / "compiler/project_covac-processors/1.cpp").read_bytes()
                if baseline is None:
                    baseline = runner
                self.assertEqual(runner, baseline, "the dialect must not change generated initialization")

    def test_host_standard_rejects_cpp98(self):
        self.put("Data.cova", "struct Data {};")
        self.generate("--host-std", "98", error="host-std")
        self.assertFalse(self.outputs())

    def test_dictionary_annotations_queries_and_repeated_markers(self):
        self.put("Data.cova", """#Marker #Seed(value = 3) struct Data {
            #Tag(7) int value;
            #Update(order = 10) #Bind("a") #Bind("b") void step() {}
            void ignored() {}
        };
        #game::Tag int score() { return 0; }""")
        self.put("Check.cpp", """struct Check : cova::Processor<Check> {
            void process(cova::Context& ctx) override {
                int total = 0;
                for (const auto& cls : ctx.classes("Marker")) {
                    const auto& m = cls.methods.front();
                    if (!m.has("Update") || m.find("Missing") ||
                        m.find("Bind") != &m.annotation("Bind")) ctx.error("bad lookup");
                    std::string names;
                    for (const cova::Annotation& bind : m.annotations("Bind"))
                        names += bind.get<std::string>(0);
                    if (names != "ab") ctx.error("lost repeated annotations");
                    const cova::annotation& seed = cls.annotation("Seed");
                    int initial = seed.get<int>("value") + m.annotation("Update").get<int>("order");
                    ctx.insertCpp(m.bodyStart(), "value = " + std::to_string(initial) + ";");
                    ++total;
                }
                for (const auto& method : ctx.methods("Update"))
                    total += method.annotation("Update").get<int>("order", 0);
                for (const auto& field : ctx.fields("Tag"))
                    total += field.annotation("Tag").get<int>(0);
                for (const auto& fn : ctx.functions("game::Tag"))
                    total += fn.annotation("game::Tag").get<int>("missing", 2);
                ctx.addMember("Data", "int total = " + std::to_string(total) + ";");
            }
        };
""", self.annotation)
        self.put("main.cpp", """#include <Data.hpp>
            int main() {
                Data data;
                data.step();
                return data.total != 20 || data.value != 13;
            }""")
        self.generate(error="--allow-annotations")
        self.generate("--allow-annotations")
        self.build_run()
        self.generate("--allow-annotations", "--host-std", "11")
        if not MS_DRIVER:
            # Reject post-C++11 extensions in the generated host program.
            self.command([CXX, "-std=c++11", "-pedantic-errors", "-fsyntax-only",
                          "-I" + str(ROOT / "tools/covac/processor"), "-I" + str(self.annotation),
                          self.out / "compiler/project_covac-processors/1.cpp"])
        self.build_run(standard=11)

    def test_dictionary_arguments_preserve_unevaluated_cpp_source(self):
        self.put("Data.cova", """#Tag(text = "a,b", pair = std::pair<int, int>{2, 3},
            n = std::max(1, 4)) struct Data {};""")
        self.put("Check.cpp", """#include <algorithm>
            #include <utility>
            struct Check : cova::Processor<Check> {
                void process(cova::Context& ctx) override {
                    const cova::Annotation& tag = ctx.classes().front().annotation("Tag");
                    auto pair = tag.get<cova::Expression>("pair").spelling;
                    if (tag.get<std::string>("text") != "a,b" || pair != "std::pair<int, int>{2, 3}" ||
                        tag.get<cova::Expression>("n").spelling != "std::max(1, 4)") ctx.error("argument changed");
                }
            };
""", self.annotation)
        for standard in ("11", "14", "17", "20"):
            with self.subTest(host_standard=standard):
                self.generate("--allow-annotations", "--host-std", standard)

    def test_project_compiler_runs_without_native_toolchain(self):
        self.put("Value.cpp", """struct Read : cova::Processor<Read> {
            void process(cova::Context& ctx) override {
                for (const auto& c : ctx.classes("Value"))
                    ctx.addMember(c.qualified, "int n = " + std::to_string(c.annotation("Value").get<int>(0)) + ";");
            }
        };""", self.annotation)
        self.put("Data.cova", "#Value(1) struct Data {};")
        self.generate("--allow-annotations")
        tool = self.out / "compiler" / ("covac.exe" if sys.platform == "win32" else "covac")
        before = tool.stat().st_mtime_ns
        self.put("Data.cova", "#Value(42) struct Data {};")
        subprocess.run([tool, "transpile", self.project, "-o", self.out],
                       cwd=self.tmp, env=dict(os.environ, PATH=""), check=True)
        self.assertEqual(before, tool.stat().st_mtime_ns)
        self.assertIn("int n = 42", (self.out/"include/detail/Data.hpp").read_text())
        self.assertFalse((self.out/"host").exists())

    def test_dictionary_rejects_duplicate_named_arguments(self):
        self.put("Data.cova", "#Tag(n = 1, n = 2) struct Data {};")
        self.put("Check.cpp", """struct Check : cova::Processor<Check> {
            void process(cova::Context&) override {}
        };
""", self.annotation)
        self.generate("--allow-annotations", error="duplicate")
        self.assertFalse(self.outputs())

    def test_dictionary_fallback_does_not_mask_wrong_type(self):
        self.put("Data.cova", '#Tag(weight = "heavy") struct Data {};')
        self.put("Check.cpp", """struct Check : cova::Processor<Check> {
            void process(cova::Context& ctx) override {
                ctx.classes().front().annotation("Tag").get<int>("weight", 0);
            }
        };
""", self.annotation)
        self.generate("--allow-annotations", error="weight")
        self.assertFalse(self.outputs())

    def test_private_header_supplies_processor_base(self):
        self.put("Bases.hpp", """#pragma once
            #include <annotation.hpp>
            namespace bridge {
                template<class T> struct Pass : cova::Processor<T> {};
            }""", self.annotation)
        self.put("Rules.cpp", """#include <Bases.hpp>
            struct Helper {};
            class Export final : public Helper, public bridge::Pass<Export> {
                void process(cova::Context& ctx) override {
                    for (const auto& cls : ctx.classes("Visible"))
                        ctx.addMember(cls.qualified, "int value = 23;");
                }
            };""", self.annotation)
        self.put("Data.cova", "#Visible struct Data {};")
        self.put("main.cpp", "#include <Data.hpp>\nint main() { return Data{}.value != 23; }")
        self.assertIn("Executed 1 processor(s)", self.generate("--allow-annotations"))
        self.build_run()

    def test_repeated_marks_and_positional_defaults(self):
        self.put("Collect.cpp", """struct Collect : cova::Processor<Collect> {
            void process(cova::Context& ctx) override {
                for (const auto& cls : ctx.classes("Mark")) {
                    int digits = 0;
                    for (const auto& mark : cls.annotations("Mark"))
                        digits = 10 * digits + mark.get<int>(0, 1);
                    ctx.addMember(cls.qualified, "int digits = " + std::to_string(digits) + ";");
                }
            }
        };
""", self.annotation)
        self.put("Data.cova", "#Mark #Mark(3) struct Data {};")
        self.put("main.cpp", "#include <Data.hpp>\nint main() { return Data{}.digits != 13; }")
        self.generate("--allow-annotations")
        self.build_run()

    def test_annotation_name_is_independent_of_host_class(self):
        self.put("Score.cpp", """namespace tags {
            class Score final {
                Score() = delete;
            };
        }
        struct ReadScore : cova::Processor<ReadScore> {
            void process(cova::Context& ctx) override {
                for (const auto& cls : ctx.classes("tags::Score")) {
                    int value = cls.annotation("tags::Score").get<int>("value");
                    ctx.addMember(cls.qualified, "public: int score = " + std::to_string(value) + ";");
                }
            }
        };
""", self.annotation)
        self.put("Player.cova", "#tags::Score(value = 16) class Player {};")
        self.put("main.cpp", "#include <Player.hpp>\nint main() { return Player{}.score != 16; }")
        self.generate("--allow-annotations")
        self.build_run()

    def test_annotations_preserve_source_order_and_separate_keys_from_indexes(self):
        self.put("Data.cova", """struct Data {
            #A("left", enabled = false, 3) #B #A("right") int x = 7;
        };""")
        self.put("Inspect.cpp", """struct Inspect : cova::Processor<Inspect> {
            void process(cova::Context& ctx) override {
                const auto& marks = ctx.classes().front().fields.front().annotations();
                if (marks.size() != 3 || marks[0].name != "A" || marks[1].name != "B" ||
                    marks[2].name != "A") ctx.error("wrong annotation order");
                if (marks[0].get<std::string>(0) != "left" || marks[0].get<bool>("enabled", true)
                    || marks[0].get<int>(1) != 3 || marks[0].get<int>("1", 8) != 8 ||
                    marks[2].get<std::string>(0) != "right") ctx.error("mixed arguments changed");
            }
        };
""", self.annotation)
        self.put("main.cpp", "#include <Data.hpp>\nint main() { return Data{}.x != 7; }")
        self.generate("--allow-annotations")
        self.build_run()

    def test_processor_uses_named_and_positional_arguments(self):
        self.put("Scale.cpp", """struct ScaleValues : cova::Processor<ScaleValues> {
            void process(cova::Context& ctx) override {
                for (const auto& f : ctx.fields("Scale")) {
                    const auto& scale = f.annotation("Scale");
                    const auto& method = scale.get<std::string>(0);
                    const auto factor = std::to_string(scale.get<int>("factor"));
                    ctx.addMember(f.owner, "int " + method + "() const { return " + f.name
                                           + " * " + factor + "; }");
                    ctx.addMember(f.owner, "int scale = " + factor + ";");
                }
            }
        };
""", self.annotation)
        self.put("Data.cova", 'struct Data { #Scale("scaled", factor = 5) int x = 7; };')
        self.put("main.cpp", """#include <Data.hpp>
            int main() { Data d; return d.scaled() != 35 || d.scale != 5; }""")
        self.generate("--allow-annotations")
        self.build_run()

    def test_multiple_annotations_and_host_helper(self):
        self.put("Rules.cpp", """int multiply(int value, int factor) { return value * factor; }
            struct Calculate : cova::Processor<Calculate> {
                void process(cova::Context& ctx) override {
                    for (const auto& cls : ctx.classes("Input")) {
                        int value = multiply(cls.annotation("Input").get<int>(0),
                                             cls.annotation("Factor").get<int>("n"));
                        ctx.addUnit("Total", "int total() { return " + std::to_string(value) + "; }");
                    }
                }
            };
""", self.annotation)
        self.put("Data.cova", "#Input(6) #Factor(n = 7) struct Data {};")
        self.put("main.cpp", "#include <Total.hpp>\nint main() { return total() != 42; }")
        self.generate("--allow-annotations")
        self.assertFalse(any("Rules" in path for path in self.outputs()))
        self.build_run()

    def test_processors_require_opt_in_even_without_annotations(self):
        self.put("App.cova", "struct App {};")
        self.put("processors/Check.cpp", "void process(cova::Context&) {}", self.annotation)
        self.generate(error="--allow-annotations")
        self.assertFalse(self.outputs())

    def test_same_round_builtin_and_custom_cst(self):
        self.put("Inspect.cpp", r"""struct Inspect : cova::Processor<Inspect> {
            void process(cova::Context& ctx) override {
                auto tag = ctx.annotations("Inspect").at(0);
                auto type = tag.subject();
                auto pack = ctx.annotations("Pack").at(0);
                auto inc = ctx.annotations("include").at(0);
                auto root = ctx.root(tag.span().fileId);
                if (ctx.roots().size() != 2) ctx.error("CST root count");
                if (root.type() != "translation_unit") ctx.error("CST root kind");
                auto branch = ctx.annotations("if").at(0).parent();
                if (branch.parent() != root || tag.parent() != branch.field("body"))
                    ctx.error("CST annotation parent");
                if (type != pack.subject()) ctx.error("CST stacked tags");
                if (ctx.cst(*ctx.findClass("Data")) != type) ctx.error("CST type identity");
                if (type.field("name").text() != "Data") ctx.error("CST name");
                if (tag.field("name").fieldName() != "name") ctx.error("CST field name");
                if (!tag.firstChild().named() || tag.field("arguments").firstChild().named()) ctx.error("CST named flag");
                if (tag.firstChild().text() != "#") ctx.error("CST marker");
                if (pack.arguments().at(0).text() != "1") ctx.error("CST pack size");
                if (inc.arguments().at(0).text() != "\"cstdint\"") ctx.error("CST include literal");
                if (!pack.nextSibling().extra()) ctx.error("CST comment");
                if (tag.arguments().at(0).text() != "17") ctx.error("CST custom argument");
                auto field = ctx.cst(ctx.findClass("Data")->fields.at(0));
                if (field.type() != "field_declaration" || field.parent() != type.field("body"))
                    ctx.error("field mismatch");
                ctx.addInclude(tag, "vector");
                ctx.addMember("Data", "int answer() const { return 17; }");
            }
        };
""", self.annotation)
        self.put("A.cova", "struct Other {};")
        self.put("B.cova", """// 中文
            #include("cstdint")
            #if(1) {
            #Pack(1) /* stacked */ #Inspect(/* value */ 17)
            struct Data { char x; int y; };
            }""")
        self.put("main.cpp", """#include <B.hpp>
            static_assert(sizeof(Data) == 5, "pack");
            int main() { return Data{}.answer() != 17; }""")
        self.generate("--allow-annotations", "--host-std", "11")
        self.assertIn("#include <vector>", (self.out / "include/B.hpp").read_text())
        self.build_run()

    def test_native_processors_in_one_file_share_annotation_data(self):
        self.put("Helpers.hpp", "#pragma once\nstatic int scale(int x) { return 2 * x; }", self.annotation)
        self.put("Rules.cpp", """#include <Helpers.hpp>
            struct AddScore : cova::Processor<AddScore> {
                void process(cova::Context& context) override {
                    for (const auto& cls : context.classes("Score")) {
                        int n = scale(cls.annotation("Score").get<int>(0));
                        context.addMember(cls.qualified, "public: int score = " + std::to_string(n) + ";");
                    }
                }
            };
            struct SumScores : cova::Processor<SumScores> {
                void process(cova::Context& ctx) override {
                    int total = 0;
                    for (const auto& cls : ctx.classes("Score")) {
                        if (!cls.fields.empty()) ctx.error("unexpected processor output in snapshot");
                        total += cls.annotation("Score").get<int>(0);
                    }
                    ctx.addUnit("game/Sum", "int sum() { return " + std::to_string(total) + "; }");
                }
            };
""", self.annotation)
        self.put("Data.cova", "#Score(5) class A {}; #Score(2) struct B {};")
        self.put("main.cpp", """#include <Data.hpp>
            #include <game/Sum.hpp>
            int main() { return A{}.score != 10 || B{}.score != 4 || sum() != 7; }""")
        self.generate("--allow-annotations")
        self.assertFalse(any("Rules" in path for path in self.outputs()))
        self.build_run()

    def test_native_processors_namespaces_and_literals(self):
        self.put("nested/Rules.cpp", '''namespace tags {
            struct Emit : cova::Processor<Emit> {
                void process(cova::Context& out) override {
                    // struct Emit : cova::Processor<Emit> { }
                    for (const auto& cls : out.classes("tags::Visible")) {
                        /* #not_a_mark }}} */
                        out.addMember(cls.qualified, R"src(int first() { return 4; })src");
                    }
                }
            };
        }
        namespace other {
            struct Emit : cova::Processor<Emit> {
                void process(cova::Context& out) override {
                    const char* text = R"cpp(} struct Emit : cova::Processor<Emit> { #Bogus " )cpp";
                    if (*text == '}') out.addMember("Data", "int second() { return 7; }");
                }
            };
        }
''', self.annotation)
        self.put("Data.cova", "#tags::Visible struct Data {};")
        self.put("main.cpp", """#include <Data.hpp>
            int main() { Data d; return d.first() != 4 || d.second() != 7; }""")
        self.generate("--allow-annotations")
        self.build_run()

    def test_native_duplicate_processor_across_files(self):
        self.put("App.cova", "struct App {};")
        for name in ("First.cpp", "nested/Second.cpp"):
            self.put(name, """namespace db {
                struct Build : cova::Processor<Build> {
                    void process(cova::Context& ctx) override {}
                };
            }
""", self.annotation)
        self.generate("--allow-annotations", error="duplicate host type")
        self.assertFalse(self.outputs())

    def test_annotation_and_processor_are_ordinary_identifiers(self):
        self.put("Data.cova", """struct annotation { int value = 3; };
            struct processor { int value = 5; };
            struct Data {
                annotation first;
                processor second;
            };""")
        self.put("main.cpp", """#include <Data.hpp>
            int main() { Data d; return d.first.value != 3 || d.second.value != 5; }""")
        self.generate()
        self.build_run()

    def test_native_processor_requires_opt_in_without_marks(self):
        self.put("App.cova", "struct App {};")
        self.put("Audit.cpp", """struct Audit : cova::Processor<Audit> {
            void process(cova::Context& ctx) override { ctx.error("unexpected execution"); }
        };
""", self.annotation)
        self.generate(error="--allow-annotations")
        self.assertFalse(self.outputs())

    def test_native_processors_in_root_and_subdirectory(self):
        self.put("Member.hpp", '#pragma once\nstatic const char* member() { return "int a = 3;"; }', self.annotation)
        self.put("Code.cpp", """#include <Member.hpp>
        struct NativeMember : cova::Processor<NativeMember> {
            void process(cova::Context& ctx) override {
                for (const auto& cls : ctx.classes("Tag"))
                    ctx.addMember(cls.qualified, member());
            }
        };
""", self.annotation)
        self.put("processors/Extra.cpp", """void process(cova::Context& ctx) {
            for (const auto& cls : ctx.classes("Tag"))
                ctx.addMember(cls.qualified, "int b = 7;");
        }""", self.annotation)
        self.put("Data.cova", "#Tag struct Data {};")
        self.put("main.cpp", "#include <Data.hpp>\nint main() { Data d; return d.a != 3 || d.b != 7; }")
        self.generate("--allow-annotations")
        self.build_run()

    def test_processor_aggregates_across_files_and_removes_stale_unit(self):
        self.put("game/Agent.cova", """namespace game {
            #Mark(5) class Agent {
            public:
                #Mark(2) int read() { return 1; }
                #Skip #Mark(8) int ignored() { return 100; }
            };
            #Mark(2) int bonus() { return 7; }
            int unrelated() { return 999; }
        }""")
        self.put("ui/Agent.cova", """namespace ui {
            #Mark struct Agent { #Mark(4) int read() { return 2; } };
            struct Unmarked { #Mark int read() { return 100; } };
        }""")
        self.put("processors/game/Collect.cpp", """void process(cova::Context& ctx) {
            std::string body = "int total() { return 0";
            for (const auto& cls : ctx.classes("Mark")) {
                for (const auto& m : cls.methods) {
                    if (!m.has("Mark") || m.has("Skip") || m.access != "public") continue;
                    int weight = cls.annotation("Mark").get<int>(0, 3) * m.annotation("Mark").get<int>(0);
                    body += " + " + cls.qualified + "{}." + m.name + "() * " + std::to_string(weight);
                }
            }
            for (const auto& fn : ctx.functions("Mark")) {
                body += " + " + fn.qualified + "() * " + std::to_string(fn.annotation("Mark").get<int>(0));
            }
            ctx.addUnit("game/Generated", body + "; }");
        }""", self.annotation)
        self.put("main.cpp", """#include <game/Generated.hpp>
            int main() { return total() != 48; }""")
        self.generate("--allow-annotations")
        before = self.outputs()
        self.assertIn("include/game/Generated.hpp", before)
        self.assertIn("src/game/Generated.cpp", before)
        self.build_run()
        (self.annotation / "processors/game/Collect.cpp").unlink()
        self.generate("--allow-annotations")
        self.assertFalse(any("Generated" in path for path in self.outputs()))
        self.assertIn("include/game/Agent.hpp", self.outputs())

    def test_cpp_and_type_processors_share_the_original_snapshot(self):
        self.put("Defs.cpp", """struct AppendField : cova::Processor<AppendField> {
            void process(cova::Context& ctx) override {
                for (const auto& cls : ctx.classes("Mark")) {
                    if (cls.fields.size() != 1) ctx.error("observed a pending edit");
                    if (cls.fields[0].has("Append")) ctx.addMember(cls.qualified, "int extra = 2;");
                }
            }
        };
""", self.annotation)
        self.put("Data.cova", """namespace db {
            #Mark(5) struct Data { #Append #Mark(4) int id = 1; };
        }""")
        # Both native entry points and AppendField must see the same original field.
        for name in ("First", "Second"):
            self.put("processors/" + name + ".cpp", """void process(cova::Context& ctx) {
                for (const auto& cls : ctx.classes("Mark")) {
                    if (cls.fields.size() != 1 || cls.fields[0].name != "id" ||
                        !cls.fields[0].has("Append")) ctx.error("inconsistent snapshot");
                    int value = cls.annotation("Mark").get<int>(0) + cls.fields[0].annotation("Mark").get<int>(0);
                    ctx.addMember(cls.qualified, "int valueNAME = " + std::to_string(value) + ";");
                }
            }""".replace("NAME", name), self.annotation)
        self.put("main.cpp", """#include <Data.hpp>
            int main() { db::Data d; return d.valueFirst != 9 || d.valueSecond != 9 || d.extra != 2; }""")
        self.generate("--allow-annotations")
        self.assertFalse((self.out / "host" / "batch0").exists())
        self.build_run()

    def test_processor_unfiltered_queries(self):
        self.put("App.cova", "class A {}; struct B {}; int f() { return 1; }")
        self.put("processors/Inventory.cpp", """void process(cova::Context& ctx) {
            int count = 0;
            for (const auto& cls : ctx.classes()) count++;
            for (const auto& fn : ctx.functions()) count += 10;
            if (count != 12) ctx.error("missing declarations");
            ctx.addUnit("Inventory", "int inventory() { return " + std::to_string(count) + "; }");
        }""", self.annotation)
        self.generate("--allow-annotations")
        self.assertIn("include/Inventory.hpp", self.outputs())

    def test_flat_member_views_across_files_and_repeated_markers(self):
        self.put("Inspect.cpp", """#include <type_traits>
            struct Inspect : cova::Processor<Inspect> {
                void process(cova::Context& ctx) override {
                    int fields = 0; int methods = 0;
                    for (auto&& f : ctx.fields()) {
                        static_assert(std::is_same<decltype(f), const cova::Field&>::value, "field view");
                        ++fields;
                    }
                    for (auto&& m : ctx.methods()) {
                        static_assert(std::is_same<decltype(m), const cova::Method&>::value, "method view");
                        ++methods;
                    }
                    if (fields != 3 || methods != 3) ctx.error("unexpected member count");
                    for (auto&& f : ctx.fields("Tag")) {
                        static_assert(std::is_same<decltype(f), const cova::Field&>::value, "filtered field view");
                        int n = 0;
                        for (const auto& t : f.annotations("Tag")) n = n * 10 + t.get<int>(0);
                        ctx.addMember(f.owner, "public: int fieldTag = " + std::to_string(n) + ";");
                    }
                    for (auto&& m : ctx.methods("Tag")) {
                        static_assert(std::is_same<decltype(m), const cova::Method&>::value, "filtered method view");
                        int n = 0;
                        for (const auto& t : m.annotations("Tag")) n = n * 10 + t.get<int>(0);
                        ctx.addMember(m.owner, "public: int methodTag = " + std::to_string(n) + ";");
                    }
                }
            };
""", self.annotation)
        self.put("ui/Data.cova", """namespace ui {
            class Data { #Tag(1) #Tag(2) int id; int ignored; #Tag(3) void run() {} };
        }""")
        self.put("db/Data.cova", """namespace db {
            struct Data { #Tag(4) int id; #Tag(5) #Tag(6) void run() {} void idle() {} };
        }""")
        self.put("main.cpp", """#include <ui/Data.hpp>
            #include <db/Data.hpp>
            int main() {
                ui::Data u{};
                db::Data d{};
                return u.fieldTag != 12 || u.methodTag != 3 || d.fieldTag != 4 || d.methodTag != 56;
            }""")
        self.generate("--allow-annotations")
        self.build_run()

    def test_namespaced_and_repeated_annotations(self):
        self.put("Data.cova", """#Priority(1) #tags::Priority(2) #::tags::Priority struct Data {};""")
        self.put("processors/ReadTags.cpp", """void process(cova::Context& ctx) {
            for (const auto& cls : ctx.classes("tags::Priority")) {
                if (cls.annotation("tags::Priority").get<int>(0) != 2 || !cls.isStruct ||
                    cls.has("priority")) ctx.error("unexpected annotation name match");
                int value = cls.annotation("Priority").get<int>(0);
                for (const auto& tag : cls.annotations("tags::Priority"))
                    value = value * 10 + tag.get<int>(0, 4);
                ctx.addMember(cls.qualified, "int priority = " + std::to_string(value) + ";");
            }
        }""", self.annotation)
        self.put("main.cpp", "#include <Data.hpp>\nint main() { return Data{}.priority != 124; }")
        self.generate("--allow-annotations")
        self.build_run()

    def test_processor_rejects_new_markers(self):
        self.put("Data.cova", "#Flag struct Data {};")
        self.put("processors/Recursive.cpp", """void process(cova::Context& ctx) {
            ctx.addMember("Data", "#Flag int newer;");
        }""", self.annotation)
        self.generate("--allow-annotations", error="introduce new annotations")
        self.assertFalse(self.outputs())

    def test_processor_error_preserves_last_successful_build(self):
        self.put("Data.cova", "struct Data {};")
        self.put("processors/Check.cpp", """void process(cova::Context& ctx) {
            ctx.addUnit("Success", "int f() { return 42; }");
        }""", self.annotation)
        self.generate("--allow-annotations")
        before = self.outputs()
        self.put("processors/Check.cpp", """void process(cova::Context& ctx) {
            ctx.addUnit("Unpublished", "struct Invalid {};");
            ctx.error("missing component");
        }""", self.annotation)
        self.generate("--allow-annotations", error=r"check\.cpp: missing component")
        self.assertEqual(before, self.outputs())

    def test_processor_unit_cannot_escape_output(self):
        self.put("App.cova", "struct App {};")
        self.put("processors/Bad.cpp", """void process(cova::Context& ctx) {
            ctx.addUnit("../../Escape", "struct Escape {};");
        }""", self.annotation)
        self.generate("--allow-annotations", error="unit")
        self.assertFalse((self.tmp / "Escape.hpp").exists())
        self.assertFalse((self.tmp / "Escape.cpp").exists())

    def test_processor_unit_cannot_shadow_source(self):
        self.put("game/App.cova", "struct App {};")
        self.put("processors/Shadow.cpp", """void process(cova::Context& ctx) {
            ctx.addUnit("game/App", "struct Replacement {};");
        }""", self.annotation)
        self.generate("--allow-annotations", error="unit")

    def test_processor_duplicate_unit(self):
        self.put("App.cova", "struct App {};")
        self.put("processors/Duplicate.cpp", """void process(cova::Context& ctx) {
            ctx.addUnit("Shared", "struct One {};");
            ctx.addUnit("Shared", "struct Two {};");
        }""", self.annotation)
        self.generate("--allow-annotations", error="unit")

    def test_shared_include_path_collision(self):
        self.put("game/Unit.cova", "class Unit {};")
        self.put("game/Unit.hpp", "#pragma once\nstruct Native {};")
        self.generate(error=r"header collision: <game/unit.hpp>")
        self.assertEqual((self.cpp / "game/Unit.hpp").read_text(), "#pragma once\nstruct Native {};")
        self.assertFalse((self.out / "include/game/Unit.hpp").exists())

    def test_native_by_value_cycle_and_prefix_free_forward_header(self):
        self.put("physics/Step.hpp", """#pragma once
            #include <game/Body.fwd.hpp>
            struct Step { int value(const Body&) const; };""")
        self.put("game/Body.cova", """#include(\"physics/Step.hpp\")
            struct Body { Step step; int x = 7; int value() const { return step.value(*this); } };""")
        self.put("main.cpp", """#include <physics/Step.hpp>
            #include <game/Body.hpp>
            int Step::value(const Body& body) const { return body.x; }
            int main() { return Body{}.value() != 7; }""")
        self.generate()
        for rel in self.outputs():
            code = (self.out / rel).read_text(encoding="utf-8")
            self.assertNotRegex(code, r'#include\s+[<"](cova|cpp)/')
        self.build_run()

    def test_mutually_recursive_functions_and_incremental_write(self):
        self.put("Even.cova", "bool even(int n) { return n == 0 || odd(n - 1); }")
        self.put("Odd.cova", "bool odd(int n) { return n != 0 && even(n - 1); }")
        self.put("main.cpp", "#include <Even.hpp>\nint main() { return !even(6) || even(5); }")
        self.generate()
        self.build_run()
        before = self.outputs()
        self.assertIn("include/Even.hpp", before)
        self.generate()
        self.assertEqual(before, self.outputs())
        self.put("Even.cova", "bool even(int n) { return n ? odd(n - 1) : true; }")
        self.generate()
        after = self.outputs()
        self.assertEqual(before.keys(), after.keys())
        self.assertEqual([k for k in before if before[k] != after[k]], ["src/Even.cpp"])
        self.build_run()

    def test_file_cycle_with_acyclic_types(self):
        self.put("A.cova", "struct C { int x = 17; };\nstruct A { B b; };")
        self.put("B.cova", "struct B { C c; };")
        self.put("main.cpp", "#include <A.hpp>\nint main() { return A{}.b.c.x != 17; }")
        self.put("other.cpp", "#include <B.hpp>\nint read(B b) { return b.c.x; }")
        self.generate()
        self.build_run()

    def test_same_short_name_and_namespace_import(self):
        self.put("A.cova", "namespace ui { struct Point { int x = 2; }; }")
        self.put("B.cova", "namespace world { struct Point { int x = 3; }; }")
        self.put("Pair.cova", """namespace game::scene {
            using ui::Point;
            struct Pair { Point a; world::Point b; };
        }""")
        self.put("main.cpp", """#include <Pair.hpp>
            int main() { game::scene::Pair p; return p.a.x != 2 || p.b.x != 3; }""")
        self.generate()
        self.build_run()

    def test_cpp11_target_nested_namespace_and_constexpr(self):
        self.put("Data.cova", """namespace game { namespace scene {
            constexpr int score = 8;
            struct Stats { int value() const { return score; } };
        }}""")
        self.put("Read.cova", """using namespace game::scene;
            int read(Stats* stats) { return stats->value(); }""")
        self.put("other.cpp", """#include <Data.hpp>
            const int* address() { return &game::scene::score; }""")
        self.put("main.cpp", """#include <Data.fwd.hpp>
            #include <Data.hpp>
            #include <Read.hpp>
            const int* address();
            int main() {
                game::scene::Stats obj;
                static_assert(game::scene::score == 8, "constant expression");
                #if defined(__cpp_inline_variables)
                if (address() != &game::scene::score) return 1;
                #endif
                return *address() != 8 || read(&obj) != 8;
            }""")
        self.generate()
        for standard in (11, 14, 17, 20):
            with self.subTest(app_standard=standard):
                self.build_run(standard=standard)

    def test_insert_cpp_at_body_start_restores_default_access_for_qualified_types(self):
        self.put("Types.hpp", """#pragma once
            namespace engine { struct Base {}; struct Other {}; }
            #define META(Name, Base) public: using Bound = Name; using Parent = Base; protected:""")
        self.put("Metadata.cpp", """struct Emit : cova::Processor<Emit> {
            void process(cova::Context& ctx) override {
                for (const auto& cls : ctx.classes("Bind")) {
                    if (cls.bases.size() != 1) ctx.error("expected one base");
                    ctx.insertCpp(cls.bodyStart(), "META(" + cls.name + ", " + cls.bases.front().spelling + ")");
                }
            }
        };
""", self.annotation)
        self.put("Nodes.cova", """#include(\"Types.hpp\")
            namespace game {
                #Bind class Node : public engine::Base {
                    int value = 4;
                public:
                    int read() const { return value; }
                };
            }
            namespace ui { #Bind struct Node : public engine::Other { int value = 7; }; }
            namespace plain { struct Node { int value = 9; }; }""")
        self.put("main.cpp", """#include <Nodes.hpp>
            #include <type_traits>
            template<class T> concept PublicValue = requires(T t) { t.value; };
            static_assert(!PublicValue<game::Node> && PublicValue<ui::Node>);
            static_assert(std::is_same_v<game::Node::Bound, game::Node>);
            static_assert(std::is_same_v<game::Node::Parent, engine::Base>);
            static_assert(std::is_same_v<ui::Node::Bound, ui::Node>);
            static_assert(std::is_same_v<ui::Node::Parent, engine::Other>);
            int main() { return game::Node{}.read() != 4 || ui::Node{}.value != 7 || plain::Node{}.value != 9; }""")
        self.generate("--allow-annotations")
        detail = self.out / "include/detail"
        for ns, kind, base, access in (("game", "class", "Base", "private"),
                                       ("ui", "struct", "Other", "public")):
            header = (detail / ns / "Node.hpp").read_text(encoding="utf-8")
            self.assertRegex(header, rf"{kind} Node : public engine::{base}\s*\{{\s*\n"
                                     rf"\s*META\(\s*Node,\s*engine::{base}\s*\)\s*\n"
                                     rf"\s*{access}:\s*int value")
        self.assertNotIn("META(", (detail / "plain/Node.hpp").read_text(encoding="utf-8"))
        self.build_run()

    def test_insert_cpp_preserves_processor_and_call_order(self):
        self.put("Data.cova", "namespace game { struct Node {}; }")
        for name in ("Second", "First"):
            self.put(name + ".cpp", """struct NAME : cova::Processor<NAME> {
                void process(cova::Context& ctx) override {
                    for (const auto& cls : ctx.classes()) {
                        ctx.insertCpp(cls.bodyStart(), "int NAME_A;");
                        ctx.insertCpp(cls.bodyStart(), "int NAME_B;");
                    }
                }
            };
""".replace("NAME", name), self.annotation)
        self.put("main.cpp", """#include <Data.hpp>
            int main() {
                game::Node n{1, 2, 3, 4};
                return n.First_A != 1 || n.First_B != 2 || n.Second_A != 3 || n.Second_B != 4;
            }""")
        self.generate("--allow-annotations")
        self.build_run()

    def test_insert_cpp_around_class_and_field(self):
        self.put("Data.cova", "namespace db { struct Data { int middle; }; }")
        self.put("processors/Wrap.cpp", """void process(cova::Context& ctx) {
            for (const auto& cls : ctx.classes()) {
                ctx.insertCpp(cls.before(), "using Number = int;");
                ctx.insertCpp(cls.bodyEnd(), "Number last;");
                ctx.insertCpp(cls.after(), "using Record = Data;");
            }
            for (const auto& field : ctx.fields()) {
                ctx.insertCpp(field.before(), "Number left;");
                ctx.insertCpp(field.after(), "Number right;");
            }
        }""", self.annotation)
        self.put("main.cpp", """#include <Data.hpp>
            int main() {
                db::Record d{1, 2, 3, 4};
                return d.left != 1 || d.middle != 2 || d.right != 3 || d.last != 4;
            }""")
        self.generate("--allow-annotations")
        self.build_run()

    def test_cache_replaces_legacy_records_and_tracks_compiler_rebuild(self):
        self.put("A.cova", "struct A {};")
        self.put("B.cova", "struct B {};")
        cache = self.out / ".covac-cache"
        cache.mkdir(parents=True)
        for name, marker in (("A", b"1"), ("B", b"2"), ("Removed", b"12")):
            (cache / (name + ".bin")).write_bytes(b"covac-cache-" + marker + b"\nold data")
        unrelated = cache / "Other.bin"
        unrelated.write_bytes(b"covac-cache-backup\nkeep")
        compiler = self.tmp / COVAC.name
        shutil.copy2(COVAC, compiler)
        args = [compiler, "transpile", self.project, "-o", self.out]
        self.assertIn("0 hit, 2 miss", self.command(args))
        self.assertFalse((cache / "Removed.bin").exists())
        self.assertEqual(unrelated.read_bytes(), b"covac-cache-backup\nkeep")
        for name in ("A.bin", "B.bin"):
            self.assertTrue((cache / name).read_bytes().startswith(b"covac-cache\n"))
        self.assertIn("2 hit, 0 miss", self.command(args))
        stamp = compiler.stat().st_mtime_ns + 2000000000
        os.utime(compiler, ns=(stamp, stamp))
        self.assertIn("0 hit, 2 miss", self.command(args))
        self.assertIn("2 hit, 0 miss", self.command(args))
        self.put("Other.cova", "struct Other {};")
        self.assertIn("2 hit, 1 miss", self.command(args))
        self.assertEqual(unrelated.read_bytes(), b"covac-cache-backup\nkeep")

    def test_file_cache_metadata_corruption_and_eviction(self):
        self.put("B.cova", "struct B { int n = 1; };")
        self.put("C.cova", "struct C { B value; };")
        self.assertIn("0 hit, 2 miss", self.generate())
        self.assertIn("2 hit, 0 miss", self.generate())
        src = self.cova / "B.cova"
        old = src.stat().st_mtime_ns
        os.utime(src, ns=(old, old + 2000000000))
        self.assertIn("1 hit, 1 miss", self.generate())
        old = src.stat().st_mtime_ns
        self.put("B.cova", "struct B { int n = 123; };")
        os.utime(src, ns=(old, old))
        self.assertIn("1 hit, 1 miss", self.generate())
        self.assertIn("123", (self.out / "include/detail/B.hpp").read_text())
        cache = self.out / ".covac-cache/B.bin"
        data = bytearray(cache.read_bytes())
        data[-1] ^= 1
        cache.write_bytes(data)
        self.assertIn("1 hit, 1 miss", self.generate())
        self.put("A.cova", "struct A {};")
        self.assertIn("2 hit, 1 miss", self.generate())
        (self.cova / "A.cova").unlink()
        self.assertIn("2 hit, 0 miss", self.generate())
        self.assertFalse((self.out / ".covac-cache/A.bin").exists())
        self.assertIn("0 hit, 2 miss", self.generate("--allow-annotations"))

    def test_deferred_body_ranges_keep_wraps_and_processor_positions(self):
        self.put("Edit.cpp", """struct Edit : cova::Processor<Edit> {
            void process(cova::Context& ctx) override {
                for (const auto& m : ctx.methods("Hook"))
                    ctx.insertCpp(m.bodyStart(), "n += 2;");
            }
        };""", self.annotation)
        self.put("Calc.cova", """#include("utility")
        struct Calc {
            #Hook int run(int n = 1) {
                #if(1) { n *= 3; }
                return n;
            }
            #Hook inline int next(int n = 4) { return n; }
        };""")
        self.put("main.cpp", """#include <Calc.hpp>
        int main() { return Calc{}.run() != 9 || Calc{}.next() != 6; }""")
        self.generate("--allow-annotations")
        self.assertIn("1 hit, 0 miss", self.generate("--allow-annotations"))
        self.build_run()

    def test_insert_cpp_same_line_overloads_and_free_function_bodies(self):
        self.put("Hook.cpp", """struct Edit : cova::Processor<Edit> {
            void process(cova::Context& ctx) override {
                for (const auto& m : ctx.methods("Hook")) {
                    ctx.insertCpp(m.before(), "using Before = int;");
                    ctx.insertCpp(m.after(), "using After = Before;");
                    ctx.insertCpp(m.bodyStart(), "n += 2;");
                    ctx.insertCpp(m.bodyEnd(), "n *= 3;");
                }
                for (const auto& fn : ctx.functions("Hook")) {
                    ctx.insertCpp(fn.bodyStart(), "n += 2;");
                    ctx.insertCpp(fn.bodyEnd(), "n *= 3;");
                }
            }
        };
""", self.annotation)
        self.put("Ops.cova", """struct Ops {
            void step(int& n) { ++n; } #Hook void step(int& n, int by) { n *= by; }
        };
        #Hook void tick(int& n) { ++n; }
        #Hook inline int early(int n) { return n; }""")
        self.put("main.cpp", """#include <Ops.hpp>
            int main() {
                Ops::After n = 1;
                Ops{}.step(n);
                if (n != 2) return 1;
                Ops{}.step(n, 4);
                if (n != 48) return 2;
                tick(n);
                return n != 153 || early(1) != 3;
            }""")
        self.generate("--allow-annotations")
        detail = (self.out / "include/detail/Ops.hpp").read_text(encoding="utf-8")
        self.assertLess(detail.index("step"), detail.index("using Before"))
        self.assertLess(detail.index("using Before"), detail.rindex("step"))
        self.assertLess(detail.rindex("step"), detail.index("using After"))
        header = (self.out / "include/Ops.hpp").read_text(encoding="utf-8")
        self.assertRegex(header, r"return\s+n\s*;\s*n\s*\*=\s*3;")
        self.build_run()

    def test_insert_cpp_survives_generated_units_members_and_braced_initializers(self):
        self.put("Sample.cova", """struct Box {
            int n;
            Box(int v) : n{v} { ++n; }
            constexpr int operator()() const { return n; }
        };
        int f(int x) { return x + 4; }""")
        self.put("Edit.cpp", """struct Edit : cova::Processor<Edit> {
            void process(cova::Context& ctx) override {
                ctx.addUnit("Extra", "struct Other {};");
                ctx.addDeclaration("Box", "int value() { return 1; }");
                ctx.addMember("Box", "public: int doubled() const { return n * 2; }");
                for (const auto& fn : ctx.functions()) {
                    ctx.insertCpp(fn.before(), "using Before = int;");
                    ctx.insertCpp(fn.after(), "using After = Before;");
                    ctx.insertCpp(fn.bodyStart(), "x += 1;");
                }
                for (const auto& field : ctx.fields()) ctx.insertCpp(field.after(), "private:");
                for (const auto& m : ctx.methods()) {
                    if (m.name == "Box") {
                        ctx.insertCpp(m.bodyStart(), "n += 3;");
                        ctx.insertCpp(m.bodyEnd(), "n *= 7;");
                    } else {
                        ctx.insertCpp(m.before(), "[[nodiscard]]");
                        ctx.insertCpp(m.bodyStart(), "if (n) return n + 2;");
                    }
                }
            }
        };
""", self.annotation)
        self.put("main.cpp", """#include <Sample.hpp>
            int main() {
                Box b(2);
                After x = b();
                return x != 44 || b.doubled() != 84 || f(4) != 9 || value() != 1;
            }""")
        self.generate("--allow-annotations")
        self.build_run()

    def test_insert_cpp_rejects_declaration_without_body(self):
        self.put("Data.cova", "struct Data { void stub(); };")
        self.put("processors/Edit.cpp", """void process(cova::Context& ctx) {
            for (const auto& m : ctx.methods()) ctx.insertCpp(m.bodyStart(), "return;");
        }""", self.annotation)
        self.generate("--allow-annotations", error="no body")
        self.assertFalse(self.outputs())

    def test_class_macro_base_metadata_preserves_order_and_nested_templates(self):
        self.put("Bases.hpp", """#pragma once
            namespace lib {
                struct Root {};
                template<class T, class U> struct Pair {};
                struct Hidden {};
                struct More {};
            }""")
        self.put("Inspect.cpp", """struct Inspect : cova::Processor<Inspect> {
            void process(cova::Context& ctx) override {
                for (const auto& cls : ctx.classes()) {
                    if (cls.name == "Entity") {
                        const char* names[] = {"Root", "Pair", "Hidden", "More"};
                        const char* spellings[] = {"lib::Root", "lib::Pair<int,lib::Pair<long,float>>",
                                               "lib::Hidden", "lib::More"};
                        const char* access[] = {"public", "protected", "private", "private"};
                        if (cls.bases.size() != 4) ctx.error("unexpected number of bases");
                        for (std::size_t i = 0; i < cls.bases.size(); ++i) {
                            const cova::Base& base = cls.bases[i];
                            if (base.name != names[i] || base.spelling != spellings[i] ||
                                base.access != access[i] ||
                                base.isVirtual != (i == 0 || i == 2)) ctx.error("wrong base metadata");
                            if (base.declaration || !base.qualified.empty()) ctx.error("linked native base");
                        }
                    } else if (!cls.bases.empty()) ctx.error("unexpected bases of " + cls.qualified);
                    ctx.addMember(cls.qualified, "public: int count = " + std::to_string(cls.bases.size()) + ";");
                }
            }
        };
""", self.annotation)
        self.put("Data.cova", """#include(\"Bases.hpp\")
            class Entity final : public virtual lib::Root, protected lib::Pair<int,lib::Pair<long,float>>,
                                 virtual private lib::Hidden, lib::More {};
            struct Independent {};
            namespace unrelated { struct Root {}; }""")
        self.put("main.cpp", """#include <Data.hpp>
            int main() { return Entity{}.count != 4 || Independent{}.count != 0; }""")
        self.generate("--allow-annotations", "--host-std", "11")
        self.build_run(standard=11)

    def test_inheritance_initializer_and_defaults(self):
        self.put("Base.cova", "struct Base { virtual int read(int n = 3) const = 0; };")
        self.put("Counter.cova", """class Counter : public Base {
            int offset;
        public:
            explicit Counter(int initial = 4) : offset{initial} {}
            int read(int n = 5) const override { return n + offset; }
        };""")
        self.put("main.cpp", """#include <Counter.hpp>
            int main() { Counter c; Base& b = c; return b.read() != 7 || c.read() != 9; }""")
        self.generate()
        self.build_run()

    def test_native_templates(self):
        self.put("Box.hpp", "#pragma once\ntemplate<class T> struct Box { T value; };")
        self.put("Items.cova", """#include(\"Box.hpp\")
            #include(\"vector\")
            struct Items {
                std::vector<Box<int>> data;
                int first() const { return data.at(0).value; }
            };""")
        self.put("main.cpp", """#include <Items.hpp>
            int main() { Items list; list.data.push_back({9}); return list.first() != 9; }""")
        self.generate()
        self.build_run()

    def test_declarations_follow_owner_unit_and_namespace_with_original_field_counts(self):
        self.put("Host.hpp", '#pragma once\ninline const char* extraField() { return "public: int extra = 1;"; }', self.annotation)
        self.put("Rules.cpp", """#include <Host.hpp>
            struct Describe : cova::Processor<Describe> {
                void process(cova::Context& ctx) override {
                    for (const auto& f : ctx.fields("Extra")) ctx.addMember(f.owner, extraField());
                    for (const auto& c : ctx.classes("Count")) {
                        ctx.addDeclaration(c.qualified, "int count() { return " +
                                           std::to_string(c.fields.size()) + "; }");
                    }
                }
            };
""", self.annotation)
        self.put("Data.cova", "namespace db { #Count class Data { #Extra int id; }; }")
        self.put("view/Data.cova", "namespace ui { #Count struct Data { int x; int y; }; }")
        self.put("other.cpp", "#include <view/Data.hpp>\nint uiCount() { return ui::count(); }")
        self.put("main.cpp", """#include <Data.hpp>
            int uiCount();
            int main() { return db::count() != 1 || db::Data{}.extra != 1 || uiCount() != 2; }""")
        self.generate("--allow-annotations")
        self.build_run()

    def test_globals_and_file_local_helpers(self):
        self.put("A.cova", """int counter = 1;
            int first() { return helper(); }
            static int helper() { return ++counter; }""")
        self.put("B.cova", """#private_scope { using ::counter; }
            static int helper() { return counter + 3; }
            int second() { return helper(); }""")
        self.put("main.cpp", """#include <A.hpp>
            #include <B.hpp>
            int main() { return first() != 2 || second() != 5 || counter != 2; }""")
        self.generate()
        self.build_run()

    def test_removal_preserves_unmanaged_files(self):
        self.put("Before.cova", "struct Obsolete {};")
        self.put("Keep.cova", "int answer() { return 42; }")
        self.generate()
        unmanaged = self.out / "include" / "note.txt"
        unmanaged.write_text("keep", encoding="utf-8")
        (self.cova / "Before.cova").unlink()
        self.generate()
        remaining = self.outputs()
        self.assertFalse(any("Before" in name or "Obsolete" in name for name in remaining))
        self.assertEqual(unmanaged.read_text(encoding="utf-8"), "keep")
        self.put("main.cpp", "#include <Keep.hpp>\nint main() { return answer() != 42; }")
        self.build_run()

    def test_qualified_function_import_and_indirect_return_type(self):
        self.put("api/Point.cova", "namespace data { struct Point { int x = 2; }; }")
        self.put("api/Factory.cova", """namespace data {
            int count() { return 5; }
            Point* get() { static Point p; return &p; }
        }""")
        self.put("math/Calc.cova", """namespace math {
            using data::count;
            int result() { return count() + data::get()->x; }
        }""")
        self.put("main.cpp", """#include <math/Calc.hpp>
            int main() { return math::result() != 7 || math::count() != 5; }""")
        self.generate()
        api = (self.out / "include/math/Calc.hpp").read_text()
        self.assertIn("Factory.hpp", api)
        self.assertIn("using data::count", api)
        self.build_run()

    def test_public_and_private_using_dependencies(self):
        self.put("Format.cova", "namespace fmt { inline int general(int x){ return x+1; } }")
        self.put("Hidden.cova", "namespace secret { int offset(){ return 4; } }")
        self.put("Export.cova", "namespace api { using fmt::general; }")
        self.put("Check.cova", """
            #private_scope { namespace check { using secret::offset; } }
            namespace check {
                using fmt::general;
                struct Reader { inline int read() const { return general(1); } };
                int run() { return offset() + general(2); }
            }
        """)
        self.put("main.cpp", """
            #include <Export.hpp>
            #include <Check.hpp>
            int main(){ return api::general(0)!=1 || check::Reader{}.read()!=2 || check::run()!=7; }
        """)
        self.generate()
        api = (self.out / "include/Check.hpp").read_text()
        cpp = (self.out / "src/Check.cpp").read_text()
        self.assertNotIn("Hidden.hpp", api)
        self.assertNotIn("secret::offset", api)
        self.assertLess(cpp.index("Hidden.hpp"), cpp.index("using secret::offset"))
        self.assertNotIn("using fmt::general", cpp)
        self.build_run()

    def test_conditional_using_keeps_its_guard(self):
        self.put("Source.cova", "namespace src { int choose(){return 1;} }")
        self.put("Facade.cova", """
            namespace api {
            #if(0) {
                using src::choose;
            } #else {
                inline int choose(){return 2;}
            }
            }
        """)
        self.put("main.cpp", "#include <Facade.hpp>\nint main(){return api::choose()!=2;}")
        self.generate()
        self.build_run()

    def test_same_unit_using_after_definition(self):
        self.put("Local.cova", """
            namespace fmt { inline int general(){ return 9; } }
            namespace api { using fmt::general; inline int run(){ return general(); } }
        """)
        self.put("main.cpp", "#include <Local.hpp>\nint main(){ return api::run()!=9; }")
        self.generate()
        self.build_run()

    def test_large_source_and_aligned_types_in_processor(self):
        self.put("Records.cova", "// " + "x" * 90000 + "\n" + "".join(
            f"#Record struct alignas(8) Data{i} {{ int n; }};\n" for i in range(80)))
        self.put("Check.cpp", """
            #include <annotation.hpp>
            struct Check : cova::Processor<Check> {
                void process(cova::Context& ctx) override {
                    if (!ctx.findClass("Data79") || !ctx.findClass("Data0"))
                        ctx.error("missing aligned declarations");
                }
            };""", self.annotation)
        self.generate("--allow-annotations")

    def test_literals_and_comments(self):
        self.put("Path With Spaces/Mix.cova", '''// #Nonexistent {{{
            struct Mix {
                /* template<typename T> } */
                int read() const {
                    auto s = R"tag(#Getter("x") } { #include foo)tag";
                    return s[0] == '#' ? 9 : 0;
                }
            };''')
        self.put("main.cpp", """#include <Path With Spaces/Mix.hpp>
            int main() { return Mix{}.read() != 9; }""")
        self.generate()
        self.build_run()

    def test_unconsumed_annotations_need_no_declaration(self):
        self.put("Data.cova", "struct Data { #NoSuch(text = 7) int value = 9; };")
        self.put("main.cpp", "#include <Data.hpp>\nint main() { return Data{}.value != 9; }")
        self.generate("--allow-annotations")
        self.assertNotIn("NoSuch", (self.out / "include/detail/Data.hpp").read_text(encoding="utf-8"))
        self.build_run()

    def test_processor_reports_invalid_marked_field(self):
        self.put("Reject.cpp", """struct Validate : cova::Processor<Validate> {
            void process(cova::Context& ctx) override {
                for (const auto& f : ctx.fields("Reject"))
                    ctx.error("rejected field " + f.owner + "::" + f.name);
            }
        };
""", self.annotation)
        self.put("Bad.cova", "struct A { #Reject int field; };")
        self.generate("--allow-annotations", error="rejected field a::field")
        self.assertFalse(self.outputs())

    def test_business_sources_are_never_host_candidates(self):
        # A business class with a matching name must not collide with host registration.
        self.put("Fake.cova", """struct Inspect { #Inspect int field = 2; };""")
        self.put("Rules.cpp", """struct Inspect : cova::Processor<Inspect> {
            void process(cova::Context& ctx) override {
                for (const auto& f : ctx.fields("Inspect"))
                    ctx.addMember(f.owner, "int read() const { return " + f.name + "; }");
            }
        };
""", self.annotation)
        self.put("main.cpp", "#include <Fake.hpp>\nint main() { return Inspect{}.read() != 2; }")
        self.assertIn("Executed 1 processor(s)", self.generate("--allow-annotations"))
        self.build_run()

    def test_native_processor_includes_cross_file_aliases(self):
        self.put("A.cpp", """#include <nested/Z.hpp>
        struct Calculate : Pass<Calculate> {
            void process(cova::Context& ctx) override {
                for (const auto& cls : ctx.classes("Quantity")) {
                    auto n = twice(cls.annotation("Quantity").get<int>(0)) + bonus;
                    ctx.addMember(cls.qualified, "int result = " + std::to_string(n) + ";");
                }
            }
        };""", self.annotation)
        self.put("nested/Z.hpp", """
            template<class T> using Pass = cova::Processor<T>;
            using Score = int;
            Score twice(Score n) { return n * 2; }
            static int bonus = 2;""", self.annotation)
        self.put("Data.cova", "#Quantity(20) struct Data {};")
        self.put("main.cpp", "#include <Data.hpp>\nint main() { return Data{}.result != 42; }")
        self.generate("--allow-annotations")
        self.build_run()

    def test_native_processor_registration_and_no_cova_host(self):
        self.put("Data.cova", "struct Data {};")
        self.put("Bad.cova", "struct Old {};", self.annotation)
        self.generate("--allow-annotations", error="native .cpp")
        (self.annotation / "Bad.cova").unlink()
        self.put("Only.cpp", """#include <annotation.hpp>
            struct Ignore : cova::ProcessorBase {
                void process(cova::Context& ctx) override { ctx.error("unregistered type executed"); }
            };
            struct First : cova::Processor<First> {
                void process(cova::Context& ctx) override { ctx.addMember("Data", "int first;"); }
            };
            struct Second : cova::Processor<Second> {
                void process(cova::Context& ctx) override { ctx.addMember("Data", "int second;"); }
            };
        """, self.annotation)
        self.assertIn("Executed 2 processor(s)", self.generate("--allow-annotations"))
        self.assertFalse((self.out / "host/registry").exists())
        header = (self.out / "include/detail/Data.hpp").read_text()
        self.assertLess(header.index("int first"), header.index("int second"))

    def test_explicit_manifest_selects_only_listed_sources(self):
        self.put("Ignore.cpp", "#error this file is outside the manifest", self.annotation)
        self.put("nested/Check.cpp", """struct Check : cova::Processor<Check> {
            void process(cova::Context& ctx) override {
                for (const auto& cls : ctx.classes("Chosen"))
                    ctx.addMember(cls.qualified, "int selected = 1;");
            }
        };""", self.annotation)
        self.put("Data.cova", "#Chosen struct Data {};")
        sources = self.tmp / "host source list"
        sources.write_text("nested/Check.cpp\n", encoding="utf-8")
        self.generate("--allow-annotations", "--annotation-list", sources)
        self.assertIn("int selected", (self.out / "include/detail/Data.hpp").read_text(encoding="utf-8"))
        sources.write_text("../cova/Data.cova\n", encoding="utf-8")
        self.generate("--allow-annotations", "--annotation-list", sources, error="invalid annotation input")

    def test_native_member_operators(self):
        self.put("Vec.cova", """struct Vec {
            int x;
            Vec operator+(const Vec& other) const { return { x + other.x }; }
            bool operator==(const Vec&) const = default;
            explicit operator bool() const { return x != 0; }
        };""")
        self.put("main.cpp", """#include <Vec.hpp>
            int main() { Vec v = Vec{1} + Vec{2}; return !(v == Vec{3} && v); }""")
        self.generate()
        self.build_run()

    def test_output_protects_unmanaged_header(self):
        self.put("User.cova", "struct User {};")
        path = self.out / "include/User.hpp"
        path.parent.mkdir(parents=True)
        path.write_text("handwritten", encoding="utf-8")
        self.generate(error="unmanaged")
        self.assertEqual(path.read_text(encoding="utf-8"), "handwritten")

    def test_infinite_value_layout(self):
        self.put("A.cova", "struct A { B b; };")
        self.put("B.cova", "struct B { A a; };")
        self.generate(error="cycl|circular")

    def test_duplicate_definition(self):
        self.put("One.cova", "class Widget {};")
        self.put("Two.cova", "class Widget {};")
        self.generate(error="duplicat|redef|already defined")

    def test_template_types_and_members_in_headers(self):
        self.put("Box.cova", """template<class T> struct Box { T value; T get() {return value;} };
            struct Use { template<class T> T twice(T v) {return v+v;} };
            template<class T> T one(T a) { return a; }""")
        self.put("main.cpp", "#include <Box.hpp>\nint main(){return Use{}.twice(one(Box<int>{3}.get()))!=6;}")
        self.generate()
        self.build_run()

    def test_header_only_units_drop_obsolete_sources(self):
        self.put("Only.cova", "struct Only { int answer() { return 42; } };")
        self.generate()
        source = self.out / "src/Only.cpp"
        self.assertTrue(source.is_file())
        self.put("Only.cova", """
            #if(1) {
            struct Only { constexpr int answer() const { return 42; } };
            }
            """)
        self.put("main.cpp", "#include <Only.hpp>\nint main(){return Only{}.answer()!=42;}")
        self.generate()
        self.assertFalse(source.exists())
        self.assertNotIn("src/Only.cpp", (self.out / "cova-outputs.txt").read_text())
        self.build_run()
        self.generate("--fixed-cpp-outputs")
        self.assertTrue(source.exists())

    def test_private_initialization_requires_source(self):
        self.put("Init.cova", """#private_scope {
            namespace { struct Init { Init() {} }; Init init; }
        }""")
        self.generate()
        self.assertIn("Init init", (self.out / "src/Init.cpp").read_text())

    def test_qualified_friend_from_dependency_header(self):
        self.put("Owner.cova", """namespace demo {
            namespace fixture { struct Reader; }
            class Owner { friend struct fixture::Reader; int value = 7; };
        }""")
        self.put("Holder.cova", "namespace demo { struct Holder { Owner owner; }; }")
        self.put("main.cpp", """#include <Holder.hpp>
            namespace demo::fixture {
                struct Reader { static int get(const Owner& o) { return o.value; } };
            }
            int main() { demo::Holder h; return demo::fixture::Reader::get(h.owner) != 7; }""")
        self.generate()
        self.build_run()

    def test_smart_pointer_recursion_keeps_nested_type_dependency(self):
        self.put("Session.cova", """#include(\"memory\")
            namespace game {
                class Worker;
                struct Session {
                    struct Assignment { int id = 7; };
                    std::shared_ptr<Worker> worker;
                };
            }""")
        self.put("Worker.cova", """namespace game {
            struct Worker { Session::Assignment assignment; };
        }""")
        self.put("main.cpp", """#include <Worker.hpp>
            int main() {
                game::Session s;
                s.worker = std::make_shared<game::Worker>();
                return s.worker->assignment.id != 7;
            }""")
        self.generate()
        self.build_run()

    def test_private_nested_definition_and_friend(self):
        self.put("Owner.cova", """namespace n {
            class Owner { friend class Observer;
                State *state = nullptr;
                public: int value() {
                    int left = 1, right = 2;
                    for (int i=0, j=1; i<j; ++i) left += i;
                    return State{}.n + left + right - 3;
                }
            };
            struct Owner::State { int n=9; };
        }""")
        self.put("Observer.cova", "namespace n { class Observer { Owner obj; }; }")
        self.put("main.cpp", "#include <Owner.hpp>\nint main(){return n::Owner{}.value()!=9;}")
        self.generate()
        self.build_run()

    def test_host_qualified_alias_same_leaf(self):
        self.put("Rules.cpp", """namespace blue { using Value = int; }
            namespace red { using Value = ::blue::Value; }
            namespace other { using Value = char; }

            struct Inspect : cova::Processor<Inspect> {
                void process(cova::Context& ctx) override {
                    if (sizeof(red::Value) != sizeof(int)) ctx.error("wrong alias");
                }
            };
""", self.annotation)
        self.put("Data.cova", "struct Data {};")
        self.generate("--allow-annotations")

    def test_inline_helper_qualified_same_leaf(self):
        self.put("Blue.cova", "namespace blue { int pick() { return 7; } }")
        self.put("Use.cova", """namespace red { int pick() { return 3; } }
            struct Reader { inline int read() { return ::blue::pick(); } };""")
        self.put("main.cpp", """#include <Use.hpp>
            int main() { return Reader{}.read() != 7; }""")
        self.generate()
        self.assertNotIn("struct Reader {", (self.out / "include/Use.hpp").read_text())
        self.build_run()

    def test_namespace_function_dependencies(self):
        self.put("Blue.cova", "namespace blue { int pick() {return 2;} }")
        self.put("Red.cova", "namespace red { int pick() {return 3;} }")
        self.put("Use.cova", "namespace red { int use() {return pick();} }")
        self.put("main.cpp", "#include <Use.hpp>\nint main(){return red::use()!=3;}")
        self.generate()
        cpp = (self.out / "src/Use.cpp").read_text()
        self.assertNotIn("Blue.hpp", cpp)
        self.assertIn("red::use()", cpp)
        self.build_run()

    def test_private_helpers_and_anonymous_namespaces(self):
        for unit, value in [("First", 3), ("Second", 7)]:
            self.put(unit + ".cova", """#private_scope {
                static int SCALE(int x) { return x * 2; }
            }
            namespace app {
                namespace { int hidden() { return SCALE(NUM); } }
                #private_scope {
                    using Alias = int;
                    static Alias helper() { return hidden(); }
                }
                int UNIT() { return helper(); }
            }
            #private_scope {

            }
            """.replace("NUM", str(value)).replace("UNIT", unit))
        self.put("main.cpp", """#include <First.hpp>
            #include <Second.hpp>
            #ifdef SCALE
            #error leaked private macro
            #endif
            int main() { return app::First() != 6 || app::Second() != 14; }
        """)
        self.generate()
        for header in (self.out / "include").rglob("*.hpp"):
            self.assertNotRegex(header.read_text(), "hidden|Alias|helper|SCALE")
        self.build_run()

    def test_private_directives_and_helpers_share_scope(self):
        self.put("Local.cova", """#private_scope {

            #if(1) {
            namespace { int helper() { int v[] = {17}; return v[0]; } }
            }

        }
        int read_local() { return helper(); }""")
        self.put("main.cpp", "#include <Local.hpp>\nint main(){return read_local()!=17;}")
        self.generate()
        self.build_run()
        self.put("Local.cova", "#private_scope {\n#if(1)\n}\n#endif()\n")
        self.generate(error="expected #if block|unsupported directive")

    def test_structured_global_alias_with_trivia_and_shadowing(self):
        self.put("Enemy.cova", "namespace engine { struct Enemy { int hp = 9; }; }")
        self.put("Player.cova", """
            namespace world::game {
                namespace engine { struct Enemy { int shadow; }; }
                using Original = ::engine /* scope */ :: Enemy;
                using Target = Original;
                struct Player { Target value; int read() const { return value.hp; } };
            }""")
        self.put("Inspect.cpp", """struct Inspect : cova::Processor<Inspect> {
            void process(cova::Context& ctx) override {
                const auto* player = ctx.findClass("::world::game::Player");
                const auto* enemy = ctx.findClass("engine::Enemy");
                if (!enemy || !player || player->fields.at(0).type.declaration != enemy)
                    ctx.error("incorrect global alias target");
            }
        };
""", self.annotation)
        self.put("main.cpp", """#include <Player.hpp>
            int main() { return world::game::Player{}.read() != 9; }""")
        self.generate("--allow-annotations")
        self.build_run()

    def test_structured_using_and_function_references(self):
        self.put("Definitions.cova", """namespace lib {
            struct Item { int value = 4; };
            int read(Item obj) { return obj.value; }
        }""")
        self.put("Use.cova", """namespace app {
            using ::lib /* trivia */ :: Item;
            struct Run { Item obj; int run() { return ::lib /* trivia */ :: read(obj); } };
        }""")
        self.put("main.cpp", """#include <Use.hpp>
            int main(){return app::Run{}.run()!=4;}""")
        self.generate()
        self.build_run()

    def test_structured_include_rejects_prefixed_literals(self):
        for bad in ['#include(u8"string")', '#include(L"vector")', '#include(R"(list)")']:
            self.put("Bad.cova", bad)
            self.generate(error="include")

    def test_post_processor_split_sees_generated_class_alias(self):
        self.put("Counter.cova", """#Generate struct Counter {
            auto first() const { return 1; }
        };""")
        self.put("Expand.cpp", """struct Expand : cova::Processor<Expand> {
            void process(cova::Context& ctx) override {
                ctx.addMember("Counter", "using Result = int;");
                ctx.addMember("Counter", "Result read(int n = 3) const { return n + first(); }");
            }
        };
""", self.annotation)
        self.put("main.cpp", """#include <Counter.hpp>
            int main() { return Counter{}.read() != 4; }""")
        self.generate("--allow-annotations")
        self.assertIn("Counter::Result Counter::read(int n) const",
                      (self.out / "src/Counter.cpp").read_text())
        self.build_run()

    def test_cst_references_ignore_literals_and_comments(self):
        self.put("Hidden.cova", "struct Hidden {};")
        self.put("Visible.cova", """struct Visible {
            const char* title() const { /* Hidden::foo */ return R"(Hidden{})"; }
        };""")
        self.put("main.cpp", """#include <Visible.hpp>
            int main() { return Visible{}.title()[0] != 'H'; }""")
        self.generate()
        self.assertNotIn("Hidden.hpp", (self.out / "src/Visible.cpp").read_text())
        self.build_run()

    def test_repeated_conditional_fallback(self):
        self.put("Guard.cova", "#if(1) {} #else {} #else {}")
        self.generate(error="unmatched conditional")

    def test_native_directives_rejected(self):
        for directive in ('#define X 42', '#undef X', '#pragma once', '# include <string>',
                          '#include "a.h"', '#ifdef FLAG', '#if FLAG', '#else', '#endif',
                          '#include(a)', '#include("a", "b")', '#error bad', '#line 2'):
            for wrapper in ('%', '#private_scope {\n%\n}', 'struct S {\n%\n};', 'void f(){\n%\n}'):
                with self.subTest(directive=directive, wrapper=wrapper):
                    self.put("Bad.cova", wrapper.replace('%', directive))
                    self.generate(error="bad.cova:")

    def test_private_block_rejects_class_scope(self):
        self.put("Bad.cova", "struct A { #private_scope { int hidden; } };")
        self.generate(error="visibility blocks require file or namespace scope")

    def test_reject_old_public_block(self):
        self.put("Bad.cova", "#public { int hidden; }")
        self.generate(error="annotation needs a subject")

    def test_reject_old_private_block(self):
        self.put("Bad.cova", "#private { int hidden; }")
        self.generate(error="annotation needs a subject")

    def test_public_declarations_and_private_helpers(self):
        self.put("Api.cova", """
            #include(\"cstdint\")
            constexpr int DEFAULT_VALUE = 6;
            namespace api {
                class Reader { public: std::int32_t read() const { return local(); } };
            }
        #private_scope {
            constexpr int ADD = 3;
            namespace api { namespace { int local() { return DEFAULT_VALUE + ADD; } } }
        }
        namespace api { int read() { return Reader{}.read(); } }
        """)
        self.put("main.cpp", """#include <Api.hpp>
            #ifdef ADD
            #error private macro leaked
            #endif
            int main() { return api::read() != 9; }""")
        self.generate()
        for header in (self.out / "include").rglob("*.hpp"):
            self.assertNotIn("local()", header.read_text())
        self.build_run()

    def test_macro_block_visibility(self):
        self.put("Secret.hpp", "#define HIDDEN_VALUE 42\n")
        self.put("Demo.cova", """
            #include(\"cstdint\")
            inline int VALUE(int t) { return t+1; }
        #private_scope {
            #if(1) {
            #include(\"Secret.hpp\")
            }
        }
        struct Demo { int value() { return VALUE(HIDDEN_VALUE); } };""")
        self.put("main.cpp", """#include <Demo.hpp>
        #ifdef HIDDEN_VALUE
        #error private macro leaked
        #endif
        int main(){return Demo{}.value()!=43 || VALUE(2)!=3;}""")
        self.generate()
        self.build_run()

    def test_nested_class_struct_enum_and_qualified_return(self):
        self.put("Book.cova", """namespace ui {
            class Book {
                using Index = unsigned;
            public:
                Entry* selected = nullptr;
                enum class Page : int { first, last };
                struct Entry {
                    class Data { public: int value() const { return 3; } };
                    Data read() const { return {}; }
                    Page page() const { return Page::last; }
                };
                Entry entry() const { return {}; }
                static Index size() { return 3; }
            };
        }""")
        self.put("main.cpp", """#include <Book.hpp>
            int main() {
                auto e = ui::Book{}.entry();
                return e.read().value() != ui::Book::size() || e.page() != ui::Book::Page::last;
            }""")
        self.generate()
        self.build_run()

    def test_standalone_macro_and_access_label(self):
        self.put("Native.hpp", "#define GDCLASS(T, B) private: int id = 42;\n")
        self.put("Node.cova", """#include(\"Native.hpp\")
            #NativeNode
            struct Node { public: int run() const { return id; } };
            static_assert(sizeof(Node) >= sizeof(int), "layout");
        """)
        self.put("Bind.cpp", """struct Bind : cova::Processor<Bind> {
            void process(cova::Context& ctx) override {
                for(const auto& c:ctx.classes("NativeNode"))
                    ctx.insertCpp(c.bodyStart(), "GDCLASS(Node, Base)");
            }
        };
""", self.annotation)
        self.put("main.cpp", "#include <Node.hpp>\nint main(){return Node{}.run()!=42;}")
        self.generate("--allow-annotations")
        self.build_run()

    def test_external_values_require_named_imports(self):
        self.put("Config.cova", """
            namespace demo { constexpr int limit = 9; }
            namespace other { constexpr int limit = 3; }
        """)
        self.put("Counter.cova", """
            namespace demo {
                struct Counter {
                    inline int run(int limit) { return limit; }
                    int read() { int limit = 4; return limit; }
                };
            }
        """)
        self.put("Wildcard.cova", """
            using namespace demo;
            using namespace other;
            int run(int limit) { return limit + 1; }
        """)
        self.put("Qualified.cova", "int read_limit() { return demo::limit; }")
        self.generate()
        for rel in ("include/detail/demo/Counter.hpp", "src/Counter.cpp", "include/Wildcard.hpp",
                    "src/Wildcard.cpp", "include/Qualified.hpp", "src/Qualified.cpp"):
            self.assertNotIn("limit.hpp", (self.out / rel).read_text())
        self.put("Qualified.cova", """
            #private_scope { using demo::limit; }
            int read_limit() { return demo::limit; }
        """)
        self.put("main.cpp", """
            #include <Counter.hpp>
            #include <Qualified.hpp>
            #include <Wildcard.hpp>
            int main() {
                demo::Counter c;
                return c.run(1) != 1 || c.read() != 4 || run(2) != 3 || read_limit() != 9;
            }
        """)
        self.generate()
        self.assertNotIn("limit.hpp", (self.out / "include/Qualified.hpp").read_text())
        cpp = (self.out / "src/Qualified.cpp").read_text()
        self.assertLess(cpp.index("limit.hpp"), cpp.index("using demo::limit"))
        self.build_run()

    def test_explicit_include_can_supply_external_values(self):
        self.put("config.cova", "namespace config { constexpr int limit = 8; }")
        self.put("Public.cova", """
            #include(\"config.hpp\")
            inline int maximum() { return config::limit; }
        """)
        self.put("Private.cova", """
            #private_scope {
                #include(\"config.hpp\")
            }
            int read_limit() { return config::limit; }
        """)
        self.put("main.cpp", """
            #include <Private.hpp>
            #include <Public.hpp>
            int main() { return maximum()!=8 || read_limit()!=8; }
        """)
        self.generate()
        self.assertNotIn("config.hpp", (self.out / "include/Private.hpp").read_text())
        self.assertIn("config.hpp", (self.out / "src/Private.cpp").read_text())
        self.build_run()

    def test_public_and_private_variable_imports(self):
        self.put("Config.cova", """
            namespace config {
                constexpr int scale = 2;
                int count = 4;
            }
        """)
        self.put("Read.cova", """
            namespace app {
                using config::scale;
                struct Read {
                    inline int get() const { return scale; }
                    int next() { return ++count; }
                };
            }
            #private_scope { namespace app { using config::count; } }
        """)
        self.put("main.cpp", """
            #include <Read.hpp>
            int main() { app::Read r; return r.get()!=2 || r.next()!=5 || app::scale!=2; }
        """)
        self.generate()
        header = (self.out / "include/detail/app/Read.hpp").read_text()
        self.assertLess(header.index("scale.hpp"), header.index("using config::scale"))
        self.assertNotIn("count.hpp", header)
        self.assertIn("count.hpp", (self.out / "src/Read.cpp").read_text())
        self.build_run()

    def test_enum_and_global_dependency_graph(self):
        self.put("Types.cova", """
            struct A { inline int size() const { return m::n; } };
            using config::base;
            namespace m { inline constexpr int n = base + 1; }
            enum class Mode : int { one = m::n, two };
            inline Mode next() { return Mode::two; }
        """)
        self.put("Base.cova", "namespace config { constexpr int base = 2; }")
        self.put("main.cpp", """#include <Types.hpp>
            int main() { return int(next()) != 4 || A{}.size() != 3; }""")
        self.generate()
        self.build_run()
        self.put("Cycle.cova", "constexpr int x = y; constexpr int y = x;")
        self.generate(error="cycle")

    def test_implementation_global_initialization_order(self):
        self.put("Globals.cova", """
            int value = initial + 1;
            static int first = second + 1;
            static int second = initial;
            int check() { return first; }
            int seed() { return 41; }
            int initial = seed();
        """)
        self.put("main.cpp", "#include <Globals.hpp>\nint main() { return value != 42 || check() != 42; }")
        self.generate()
        self.build_run()

    def test_guarded_member_implementation_private_helper(self):
        self.put("Switch.cova", """
            #private_scope {
                namespace { int secret(int n) { return n + 1; } }
            }

            namespace ui {
            struct Switch {
                int number;
                Switch(int n = 1) : number(secret(n)) {}
                #if(1) {
                int read() const { return secret(number); }
                } #else {
                int read() const { return 0; }
                }
                bool operator==(const Switch& other) const {
                    return secret(number) == secret(other.number);
                }
            };
            }

        """)
        self.put("main.cpp", """
            #include <Switch.hpp>
            int main(){ ui::Switch a; return !(a == ui::Switch()) || a.read() != 3; }
        """)
        self.generate()
        self.assertNotIn("secret", (self.out / "include/Switch.hpp").read_text())
        self.build_run()

    def test_specialized_template_inline_helpers_and_pure_destructor(self):
        self.put("Values.cova", """
            namespace app {
            template<class T> struct Number { static int get() = delete; };
            template<> struct Number<int> { static int get(){ return 3; } };
            template<class T> struct Number<T*> : Number<T> {};
            struct Base { virtual ~Base() = 0; };
            struct Sub : Base { int get() { return Number<int*>::get(); } };
            }
        """)
        self.put("Reader.cova", """
            namespace helpers {
            inline int add(int n) { return n + 2; }
            struct Reader { inline int read(int n) const { return add(n); } };
            }
        """)
        self.put("main.cpp", """
            #include <Values.hpp>
            #include <Reader.hpp>
            #include <type_traits>
            static_assert(std::is_abstract_v<app::Base>);
            int main(){ app::Sub s; return helpers::Reader{}.read(s.get()) != 5; }
        """)
        self.generate()
        self.assertFalse((self.out / "src/Reader.cpp").exists())
        self.build_run()

    def test_macro_blocks_inline_and_guarded_definitions(self):
        self.put("Cfg.cova", """inline int BASE(int x) { return x+3; }
            #private_scope { constexpr int OFFSET = 2; }

            #if(1) {
            int value() { return BASE(OFFSET); }
            } #else {
            int value() { return 0; }
            }

        """)
        self.put("main.cpp", "#include <Cfg.hpp>\nint main(){return value()!=5;}")
        self.generate()
        self.build_run()

    def test_optional_empty_annotation_arguments(self):
        self.put("Check.cpp", """struct Check : cova::Processor<Check> {
            void process(cova::Context& ctx) override {
                auto tags = ctx.annotations("Tag");
                if (tags.size() != 2 || !tags[0].arguments().empty() || !tags[1].arguments().empty())
                    ctx.error("expected two no-argument tags");
            }
        };
""", self.annotation)
        self.put("Guard.cova", """#private_scope() { constexpr int hidden = 1; }
            #Tag struct A {};
            #Tag() struct B {};
            #if(0) {
            struct Pick { char x; };
            } #else {
            struct Pick { int x; };
            }
        """)
        self.put("main.cpp", """#include <Guard.hpp>
            int main() { return sizeof(Pick) != sizeof(int); }""")
        self.generate("--allow-annotations", "--host-std", "11")
        self.build_run()

    def test_direct_conditionals_split_and_select(self):
        self.put("Mode.hpp", "#pragma once\n")
        self.put("Modes.cova", """
            #include("Mode.hpp")
            #if(MODE == 1)
            int choose() { return 1; }
            #elif(MODE == 2)
            int choose() { return 2; }
            #else { int choose() { return 3; } }

            #ifdef(FAST)
            static int speed() { return 4; }
            #else
            static int speed() { return 5; }
            #if(MODE)
            #private_scope
            int offset() { return 10; }
            #else
            #private_scope
            int offset() { return 20; }

            struct Item {
                #ifndef(FAST)
                int x = 1;
                #else
                int x = 2;
                #if(MODE == 1)
                inline int read() const { return x; }
                #elif(MODE == 2)
                #define(SCALE, 2)
                int read() const { return x * SCALE; }
                #else
                int read() const { return x + 3; }
            };
            int result() {
                #ifdef(FAST)
                int local = 7;
                #else
                int local = 8;
                return 100 * choose() + 10 * speed() + offset() + Item{}.read() + local;
            }
        """)
        self.generate()
        header = (self.out / "include/Modes.hpp").read_text()
        impl = (self.out / "src/Modes.cpp").read_text()
        self.assertNotIn("offset", header)
        self.assertNotIn("speed", header)
        self.assertRegex(impl, r'#if MODE == 1\s+#elif MODE == 2\s+#pragma push_macro\("SCALE"\)\s+#undef SCALE\s+#define SCALE 2')
        for mode in (0, 1, 2):
            for fast in (False, True):
                with self.subTest(mode=mode, fast=fast):
                    flags = f"#pragma once\n#define MODE {mode}\n"
                    self.put("Mode.hpp", flags + ("#define FAST\n" if fast else ""))
                    x = 2 if fast else 1
                    expected = (100 * (mode or 3) + (40 if fast else 50) +
                                (10 if mode else 20) + [x + 3, x, x * 2][mode] + (7 if fast else 8))
                    self.put("main.cpp", '#include <Modes.hpp>\n' +
                             f"int main() {{return result() != {expected};}}")
                    self.build_run()

    def test_private_single_targets_and_directive_boundaries(self):
        self.put("Config.cova", "namespace cfg { constexpr int amount = 4; }")
        self.put("Api.cova", """
            #private_scope
            #include("algorithm")
            namespace api {
                #private_scope using cfg::amount;
                #private_scope constexpr int step = 2;
                #private_scope struct Hidden { int n = step; };
                #private_scope using Number = int;
                #private_scope Number helper(Number x) { return (std::min)(x, amount + Hidden{}.n); }
                int read() { return helper(10); }
            }
        """)
        self.put("main.cpp", "#include <Api.hpp>\nint main(){return api::read()!=6;}")
        for args in ((), ("--allow-annotations",)):
            self.generate(*args)
            self.assertIn("2 hit, 0 miss", self.generate(*args))
            api = (self.out / "include/Api.hpp").read_text()
            self.assertIn("read()", api)
            impl = (self.out / "src/Api.cpp").read_text()
            for token in ("algorithm", "cfg::amount", "step", "Hidden", "Number", "helper"):
                self.assertNotIn(token, api)
                self.assertIn(token, impl)
            self.build_run()

    def test_conditional_directives_and_declarations(self):
        self.put("Only.hpp", "#pragma once\n#define INCLUDED_VALUE 7\n")
        self.put("Guard.cova", """
            #if(0)
            #include("missing.hpp")
            #else
            #include("Only.hpp")
            #ifdef(INCLUDED_VALUE)
            using Value = int;
            #else
            using Value = double;
            #if(0)
            int read();
            #else
            int read() { return INCLUDED_VALUE; }
            #if(0)
            int count = 0;
            #else
            int count = 4;
        """)
        self.put("main.cpp", """#include <Guard.hpp>
            int main(){Value *p = &count; return read() + *p != 11;}""")
        self.generate("--allow-annotations")
        self.build_run()

    def test_invalid_single_targets(self):
        for source, reason in (
                ("#private_scope", "expected #private_scope"),
                ("struct Bad { #private_scope int field; };", "file or namespace"),
                ("int f(){ #private_scope int x; return 0; }", "file or namespace"),
                ("#else int x;", "unmatched conditional"),
                ("#if(1) int a; int b; #elif(1) int c;", "unmatched conditional"),
                ("#if(1) int a; #else int b; #else int c;", "unmatched conditional")):
            with self.subTest(source=source):
                self.put("Bad.cova", source)
                self.generate(error=reason)

    def test_conditional_arity(self):
        for directive in ("#if", "#elif", "#else(1)"):
            with self.subTest(directive=directive):
                self.put("Guard.cova", directive)
                self.generate(error="wrong arguments")
        self.put("Guard.cova", "#endif")
        self.generate(error="unsupported directive")
        self.put("Guard.cova", "#private_scope(1) { int x; }")
        self.generate(error="expected #private_scope")

    def test_preprocessor_order(self):
        self.put("Pack.cova", """

            #if(1) {
            #Pack(1)
            struct Variant { char x; int y; };
            } #else {
            struct Variant { double d; };
            }


        """)
        self.put("main.cpp", "#include <Pack.hpp>\nint main(){return sizeof(Variant)!=5;}")
        self.generate()
        self.build_run()

    def test_object_macros(self):
        self.put("Cfg.cova", """
            #define(FLAG) {
                #ifdef(FLAG) {
                    #define(API, 0x0600) {
                        struct A { int version() { return API; } };
                    }
                    #define(API, 2) {
                        struct B { int version() { return API; } };
                    }
                }
            }
            #private_scope {
                #define(LABEL, "data") { constexpr int saved = LABEL[0]; }
            }
            int read_value() {
                #define(LOCAL, saved) { return LOCAL; }
            }
        """)
        self.put("main.cpp", """#include <Cfg.hpp>
            #if defined(FLAG) || defined(API) || defined(LOCAL) || defined(LABEL)
            #error leaked
            #endif
            int main(){return read_value()!='d' || A{}.version()!=0x600 || B{}.version()!=2;}""")
        self.generate()
        self.assertNotIn("LABEL", (self.out / "include/Cfg.hpp").read_text())
        for path in ("include/Cfg.hpp", "src/Cfg.cpp"):
            text = (self.out / path).read_text()
            self.assertEqual(text.count('#pragma push_macro("API")'), 2)
            self.assertEqual(text.count('#pragma pop_macro("API")'), 2)
            self.assertLess(text.index('#pragma pop_macro("API")'), text.index("#define API 2"))
        self.build_run()

    def test_scoped_macros_restore_previous_definitions(self):
        self.put("External.hpp", '''
            #pragma once
            #define VALUE 10
            #define CALL(x) ((x) + 100)
            #define ERASE 7
        ''')
        self.put("Restore.cova", '''
            #include("External.hpp")
            #define(VALUE, 2) {
                int before(int v = VALUE) { return v + VALUE; }
                #define(VALUE, 3) {
                    int nested(int v = VALUE) { return v + VALUE; }
                }
                int after(int v = VALUE) { return v + VALUE; }
            }
            int original(int v = VALUE) { return v + VALUE; }
            #define(CALL, 4)
            int object_macro() { return CALL; }
            #define(CALL(x), ((x) + 5))
            int function_macro() { return CALL(1); }
            int restored_function() { return CALL(1); }
            #define(FRESH, 9) {
                int fresh() { return FRESH; }
                #define(FRESH, 8)
                int fresh_nested() { return FRESH; }
                int fresh_restored() { return FRESH; }
            }
            #ifdef(FRESH)
            int leaked() { return 1; }
            #else
            int leaked() { return 0; }
            #define(ERASE, 4)
            int temporary_erase() { return ERASE; }
            #undef(ERASE)
            #ifdef(ERASE)
            int explicitly_undefined() { return 0; }
            #else
            int explicitly_undefined() { return 1; }
        ''')
        self.put("main.cpp", '''
            #include <Restore.hpp>
            #if VALUE != 10 || CALL(1) != 101 || defined(FRESH) || defined(ERASE)
            #error scoped macro restoration failed
            #endif
            int main() {
                return before() != 4 || nested() != 6 || after() != 4 ||
                       original() != 20 || object_macro() != 4 ||
                       function_macro() != 6 || restored_function() != 101 ||
                       fresh() != 9 || fresh_nested() != 8 ||
                       fresh_restored() != 9 || leaked() != 0 ||
                       temporary_erase() != 4 || explicitly_undefined() != 1;
            }
        ''')
        self.generate()
        for path in ("include/Restore.hpp", "src/Restore.cpp"):
            text = (self.out / path).read_text()
            for macro, count in (("VALUE", 2), ("CALL", 2), ("FRESH", 2), ("ERASE", 1)):
                self.assertEqual(text.count(f'#pragma push_macro("{macro}")'), count)
                self.assertEqual(text.count(f'#pragma pop_macro("{macro}")'), count)
        self.build_run()

    def test_define_binds_declarations_and_split_definitions(self):
        self.put("Direct.cova", """
            #define(FWD)
            struct Later;
            #define(INIT, 2)
            int score = INIT;
            #define(BASE, 3)
            constexpr int base = BASE;
            #define(CODE, 4)
            enum class Flag { Ready = CODE };
            #define(LEN, 5)
            using Buffer = int[LEN];
            #define(WIDTH, 6)
            typedef int Row[WIDTH];
            #define(DELTA, 7)
            template<class T> T add(T x) { return x + DELTA; }
            #define(INITIAL, 8)
            template<class T> struct Box { T x = INITIAL; };
            #define(DEFAULT_ARG, 9)
            int declared(int x = DEFAULT_ARG);
            #define(TWICE(v), ((v) * 2))
            int twice(int x) { return TWICE(x); }
            class Item {
            public:
                #define(SEED, 10)
                int n = SEED;
                #define(OFFSET, 11)
                Item() { n += OFFSET; }
                #define(ARG, 12)
                int method(int x = ARG);
                #define(FACTOR, 2)
                #define(STEP, 3)
                int get(int x = STEP) const { return n + x * FACTOR; }
                #define(BOUND, 13)
                static constexpr int bound = BOUND;
            };
        """)
        self.put("main.cpp", """
            #include <Direct.hpp>
            #if defined(STEP) || defined(FACTOR) || defined(INIT) || defined(FWD) || defined(ARG)
            #error macro escaped its target
            #endif
            int declared(int x) { return x; }
            int Item::method(int x) { return x; }
            int main() {
                static_assert(sizeof(Buffer) == 5*sizeof(int) && sizeof(Row) == 6*sizeof(int));
                Item obj;
                return score != 2 || base != 3 || int(Flag::Ready) != 4 ||
                       add(1) != 8 || Box<int>{}.x != 8 || declared() != 9 ||
                       twice(7) != 14 || obj.method() != 12 || obj.get() != 27 || Item::bound != 13;
            }
        """)
        self.generate()
        fwd = (self.out / "include/Direct.fwd.hpp").read_text()
        self.assertRegex(fwd, r'#pragma push_macro\("FWD"\)\s+#undef FWD\s+#define FWD\s+struct Later;\s+#pragma pop_macro\("FWD"\)')
        for path in ("include/detail/Item.hpp", "src/Direct.cpp"):
            text = (self.out / path).read_text()
            self.assertRegex(text, r'(?s)#define FACTOR 2\s+#pragma push_macro\("STEP"\)\s+#undef STEP\s+#define STEP 3.*?get\(.*?#pragma pop_macro\("STEP"\)\s+#pragma pop_macro\("FACTOR"\)')
        self.build_run()

    def test_define_retained_source_and_cached_binding(self):
        self.put("Local.cova", """
            #private_scope {
                #define(VALUE, 14)
                constexpr int saved = VALUE;
            }
            #define(START, 15)
            static int initial = START;
            #define(PLUS, 16)
            static int helper() { return PLUS; }
            #define(STEP, 2)
            #Update(order = 10)
            int advance() {
                #define(LEFT, 3)
                #define(RIGHT, 4)
                int n = LEFT + RIGHT;
                int LEFT = 1;
                return n + LEFT + STEP + saved + initial + helper();
            }
        """)
        self.put("main.cpp", "#include <Local.hpp>\nint main(){return advance()!=55;}")
        self.generate("--allow-annotations")
        impl = self.out / "src/Local.cpp"
        first = impl.read_text()
        self.assertIn("1 hit, 0 miss", self.generate("--allow-annotations"))
        self.assertEqual(first, impl.read_text())
        for name in ("VALUE", "START", "PLUS", "STEP", "LEFT", "RIGHT"):
            # A static function has a local declaration and a separate definition.
            expected = 2 if name == "PLUS" else 1
            self.assertEqual(first.count("#define " + name), expected)
            self.assertEqual(first.count(f'#pragma push_macro("{name}")'), expected)
            self.assertEqual(first.count(f'#pragma pop_macro("{name}")'), expected)
        self.build_run()

    def test_object_macro_rejection(self):
        for bad in ("#define() {}", "#define(F(x,x), x) {}", "#define(F(x), resolve(#y)) {}", "#define(F(42), x) {}", "#define(F(x)) {}", "#undef(F(x))", "void f(){g(#x);}", "#define(X, 1+1) {}", "#define(X, 1, 2) {}",
                    "#undef(X, 1)", "#undef(123)", "#define(X)", "#undef(X) {}"):
            with self.subTest(bad=bad):
                self.put("Bad.cova", bad)
                self.generate(error="expected|invalid cova syntax")

    def test_member_pointer_alias_and_abi_tokens(self):
        self.put("Member.cova", "template<class Owner, class T> using MemberOf = T Owner::*;")
        self.put("Api.cova", """
            #include("Member.hpp")
            struct Foo { int x; int get() const { return x; } };
            #define(CALL) { #define(RETURN_TYPE, int CALL) {
                RETURN_TYPE read(Foo f) {
                    MemberOf<Foo, int> data = &Foo::x;
                    MemberOf<Foo, int() const> method = &Foo::get;
                    return f.*data + (f.*method)(); }
                }
            }
        """)
        self.put("main.cpp", """#include <Api.hpp>
            int main(){return read(Foo{2})!=4;}""")
        self.generate()
        self.build_run()

    def test_scoped_function_macro(self):
        self.put("Api.cova", """
            #private_scope {
                int actual(int x){return x + 1;}
                auto resolve(const char* name) -> int (*)(int) {
                    return name[0]=='a' ? &actual : nullptr;
                }
            }
            #define(BOX3D_FUNCTION(name), resolve(#name)) {
                int dynamic_call() { return BOX3D_FUNCTION(actual)(1); }
            }
            #define(BOX3D_FUNCTION(name), (&::name)) {
                int static_call() { return BOX3D_FUNCTION(actual)(2); }
            }
            #define(ADD(x, y), ((x)+(y))) {
                int add() { return ADD(3,4); }
            }
            #define(TEXT(name), #name) {
                const char* text() { return TEXT(hello); }
            }
        """)
        self.put("main.cpp", """#include <Api.hpp>
            #if defined(BOX3D_FUNCTION) || defined(ADD) || defined(TEXT)
            #error leaked
            #endif
            int main(){return dynamic_call()!=2 || static_call()!=3 || add()!=7 || *text()!='h';}""")
        self.generate()
        for f in ('include/Api.hpp','src/Api.cpp'):
            data=(self.out/f).read_text()
            self.assertIn('#define BOX3D_FUNCTION(name) resolve(#name)',data)
            self.assertEqual(data.count('#pragma push_macro("BOX3D_FUNCTION")'), 2)
            self.assertEqual(data.count('#pragma pop_macro("BOX3D_FUNCTION")'), 2)
        self.build_run()

    def test_object_macro_host(self):
        self.put("Inspect.cpp", """struct Inspect : cova::Processor<Inspect> {
            void process(cova::Context& c) override {
                if (c.annotations("define").size()!=1) c.error("missing macro");
            }
        };""", self.annotation)
        self.put("Cfg.cova", """#private_scope {
            #undef(LOCAL)
            #define(LOCAL, 17) { constexpr int saved = LOCAL; }
        }
        int read_value() { return saved; }""")
        self.put("main.cpp", "#include <Cfg.hpp>\nint main(){return read_value()!=17;}")
        self.generate("--allow-annotations")
        self.build_run()

    def test_nested_branch_blocks(self):
        self.put("N.cova", """namespace n {
#if(1) {
struct C {
    #if(1) {
        int value() { return 5; }
    } #else {
        int value() { return 0; }
    }
};
} #elif(0) {
struct C {};
} #else {
struct C { int x; };
}
int test() {
    #if(0) { return 0; }
    #else { return C{}.value(); }
}
}
""")
        self.put("main.cpp", "#include <N.hpp>\nint main() { return n::test()!=5; }")
        self.generate()
        self.build_run()

    def test_wrap_class_split_and_empty_projection(self):
        self.put("Player.cova", """
            #if(1)
            #define(VERSION, 2)
            class Player {
            public:
                int version() { return VERSION; }
                int other() { return VERSION+1; }
            };
            #define(HEADER_ONLY, 4) { struct Data { int x=HEADER_ONLY; }; }
            #if(0) {} #else { int live(){return 7;} }
            #define(OUTER, 5)
            #define(INNER, 6) { namespace game { int sum(){return OUTER+INNER;} } }
        """)
        self.put("main.cpp", """#include <Player.hpp>
            int main() { Player p; return p.version()!=2 || p.other()!=3 || Data{}.x!=4 ||
                live()!=7 || game::sum()!=11; }""")
        self.generate()
        for path in ("include/Player.hpp", "src/Player.cpp"):
            text = (self.out / path).read_text()
            self.assertEqual(text.count("#define VERSION 2"), 1)
            self.assertLess(text.index("#if 1"), text.index("#define VERSION 2"))
            self.assertLess(text.index("other("), text.index('#pragma pop_macro("VERSION")'))
            self.assertLess(text.index('#pragma pop_macro("VERSION")'), text.index("#endif"))
            self.assertLess(text.index('#pragma pop_macro("INNER")'), text.index('#pragma pop_macro("OUTER")'))
        self.assertNotIn("HEADER_ONLY", text)
        self.build_run()

    def test_syntax_edit_preserves_untouched_unit_handles_and_imports(self):
        self.put("Edit.cpp", """
            struct Edit : cova::Processor<Edit> {
                void process(cova::Context& ctx) override {
                    for (auto tag : ctx.annotations("Mark"))
                        ctx.directive(tag, "#define MARK 1");
                    for (const auto& m : ctx.methods("Adjust"))
                        ctx.insertCpp(m.bodyStart(), "n += 3;");
                    ctx.addMember("Target", "int other() { return value(4); }");
                }
            };
        """, self.annotation)
        self.put("First.cova", "#Mark\nstruct First {};")
        self.put("Second.cova", """
            namespace local { struct Result { int data; }; }
            using local::Result;
            struct Target {
                #Adjust
                int value(int n) { return Result{n}.data; }
            };
        """)
        self.put("main.cpp", "#include <Second.hpp>\nint main(){return Target{}.other()!=7;}")
        self.generate("--allow-annotations")
        self.build_run()

    def test_user_wrap_runs_once_and_preserves_class_group(self):
        self.put("Envelope.cpp", """struct Envelope : cova::Processor<Envelope> {
            void process(cova::Context& ctx) override {
                static int calls = 0;
                if (++calls != 1) ctx.error("duplicate execution");
                for (auto t : ctx.annotations("Envelope")) {
                    if (!t.subject()) ctx.error("missing subject");
                    auto name = t.arguments().at(0).children(true).at(0).text();
                    ctx.wrap(t, "#define " + name + " 5", "#undef " + name);
                }
            }
        };""", self.annotation)
        self.put("Custom.cova", """
            #Envelope("LEFT") {
                #Envelope("RIGHT")
                struct C {
                    int a(){ return LEFT + RIGHT; }
                    int b(){ return LEFT - RIGHT; }
                };
            }
        """)
        self.put("main.cpp", "#include <Custom.hpp>\nint main(){return C{}.a()!=10 || C{}.b()!=0;}")
        self.generate("--allow-annotations")
        for f in ("include/Custom.hpp", "src/Custom.cpp"):
            text = (self.out / f).read_text()
            self.assertEqual(text.count("#define RIGHT"), 1)
            self.assertLess(text.index("#undef RIGHT"), text.index("#undef LEFT"))
        self.build_run()

    def test_class_branch_chain_and_nested_wrappers(self):
        self.put("Choice.cova", """
            #if(0)
            struct Choice { int unused; };
            #else
            struct Choice {
                #define(LEVEL, 9)
                struct Nested { int get(){return LEVEL;} };
                int get(){ return Nested{}.get(); }
            };
        """)
        self.put("main.cpp", "#include <Choice.hpp>\nint main(){return Choice{}.get()!=9;}")
        self.generate()
        self.build_run()

    def test_header_templates_in_wrapped_block(self):
        self.put("Generic.cova", """
            #define(FACTOR, 2) {
                template<class T> struct Box {
                    T value;
                    T scaled() const { return value * FACTOR; }
                };
                template<class T> T twice(T v) { return v * FACTOR; }
            }
        """)
        self.put("main.cpp", """#include <Generic.hpp>
            int main(){return Box<int>{3}.scaled()!=6 || twice(4.5)!=9.0;}""")
        self.generate()
        self.assertFalse((self.out / "src/Generic.cpp").exists())
        self.build_run()

    def test_wrap_handle_survives_include_only_branch(self):
        self.put("A.cova", """#if(1) { #include("cstdint") }
            struct First { int value; };
        """)
        self.put("B.cova", """struct Second { int other; };
            int answer(){return 0;}""")
        self.put("Insert.cpp", """struct Insert : cova::Processor<Insert> {
            void process(cova::Context& c) override {
                for (const auto& f : c.functions())
                    if (f.name == "answer") c.insertCpp(f.bodyStart(), "return 42;");
            }
        };""", self.annotation)
        self.put("main.cpp", "#include <B.hpp>\nint main(){return answer()!=42;}")
        self.generate("--allow-annotations")
        self.build_run()

    def test_qualified_call_in_direct_initializer_tracks_header(self):
        self.put("Paths.cova", "namespace save_paths { int normalize_source_io_path(int p) { return p; } }")
        self.put("Read.cova", """
            struct ReadFile { ReadFile(int, bool) {} };
            template<class T> void read(int path) {
                ReadFile in(save_paths::normalize_source_io_path(path), true);
            }
        """)
        self.put("main.cpp", "#include <Read.hpp>\nint main() { read<int>(1); }")
        self.generate()
        self.assertIn("#include <Paths.hpp>", (self.out / "include/Read.hpp").read_text())
        self.build_run()

    def test_cpp_nested_templates_and_exported_entry(self):
        self.put("abi.hpp", "#pragma once\n#define PROJECT_API\n")
        self.put("Entry.cova", r"""
#include("abi.hpp")
#include("memory")
#include("vector")
namespace {
int local_value() { return 42; }
}
struct Handler {
    std::shared_ptr<std::vector<std::shared_ptr<int>>> items =
        std::make_shared<std::vector<std::shared_ptr<int>>>();
    int read(int state) { return state; }
};
#private_scope {
#define(EXPORTED_INT, PROJECT_API int) {
extern "C" EXPORTED_INT entry(int value) {
    Handler h;
    auto self = &h;
    auto resume = &Handler::read;
    return (self->*resume)(decltype(local_value())(-1)) + local_value() + (value >> 1);
}
}
}
""")
        self.put("main.cpp", 'extern "C" int entry(int);\nint main() { return entry(2) != 42; }')
        self.generate()
        header = (self.out / "include/Entry.hpp").read_text()
        source = (self.out / "src/Entry.cpp").read_text()
        self.assertNotIn("entry(", header)
        self.assertNotIn("local_value", header)
        self.assertIn('#define EXPORTED_INT PROJECT_API int', source)
        self.assertIn('extern "C" EXPORTED_INT', source)
        self.assertIn('#pragma pop_macro("EXPORTED_INT")', source)
        self.build_run(standard=17)

    def test_unbalanced_conditionals(self):
        self.put("Option.cova", "#if(VERSION)\n")
        self.generate(error="#if|preprocessor|conditional|directive")


if __name__ == "__main__":
    unittest.main(argv=sys.argv[:1], verbosity=2)

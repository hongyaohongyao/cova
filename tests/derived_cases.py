"""Native C++ processors reading dictionary annotations, using Integration's fixtures."""


class DerivedCases:
    def test_derived_processors_share_snapshot_and_keep_instance_state(self):
        self.put("rules/Weights.cpp", """namespace game { namespace rules {
            class AddWeight final : public ::cova::Processor {
                int next;
            public:
                AddWeight() : next(10) {}
                void process(cova::Context& ctx) override {
                    for (const auto& cls : ctx.classes("game::rules::Weight")) {
                        int n = next++ + cls.annotation("game::rules::Weight").get<int>("value");
                        ctx.addMember(cls.qualified, "public: int score = " + std::to_string(n) + ";");
                    }
                }
            };

            struct SumWeights : cova::Processor {
                void process(cova::Context& ctx) override {
                    int sum = 0;
                    for (const auto& cls : ctx.classes("game::rules::Weight")) {
                        if (!cls.fields.empty()) ctx.error("processor observed pending edits");
                        sum += cls.annotation("game::rules::Weight").get<int>("value");
                    }
                    ctx.addUnit("game/Total", "int total() { return " + std::to_string(sum) + "; }");
                }
            };
        }}

        COVA_PROCESSOR(game::rules::AddWeight)
        COVA_PROCESSOR(game::rules::SumWeights)""", self.annotation)
        self.put("Data.cova", """namespace data {
            #game::rules::Weight(value = 2) class A {};
            #::game::rules::Weight(value = 5) struct B {};
        }""")
        self.put("main.cpp", """#include <Data.hpp>
            #include <game/Total.hpp>
            int main() { return data::A{}.score != 12 || data::B{}.score != 16 || total() != 7; }""")
        self.generate("--allow-annotations")
        self.assertFalse(any("Weights" in path for path in self.outputs()))
        self.build_run()

    def test_derived_duplicate_processor_in_different_files(self):
        self.put("Data.cova", "struct Data {};")
        for path in ("A.cpp", "nested/B.cpp"):
            self.put(path, """namespace game {
                struct Scan : public cova::Processor {
                    void process(cova::Context&) override {}
                };
            }

            COVA_PROCESSOR(game::Scan)""", self.annotation)
        self.generate("--allow-annotations", error="duplicate host type")
        self.assertFalse(self.outputs())

    def test_derived_processor_requires_opt_in_without_annotations(self):
        self.put("Data.cova", "struct Data {};")
        self.put("Rules.cpp", """struct Audit : cova::Processor {
            void process(cova::Context& ctx) override { ctx.error("unexpected execution"); }
        };

        COVA_PROCESSOR(Audit)""", self.annotation)
        self.generate(error="--allow-annotations")
        self.assertFalse(self.outputs())

    def test_derived_processor_names_are_namespace_qualified(self):
        for ns in ("ui", "game"):
            self.put(ns + "/Rules.cpp", """namespace NAME {
                struct Emit : public cova::Processor {
                    void process(cova::Context& ctx) override {
                        for (const auto& cls : ctx.classes("tags::Visible"))
                            ctx.addMember(cls.qualified, "bool NAME = true;");
                    }
                };
            }

        COVA_PROCESSOR(NAME::Emit)""".replace("NAME", ns), self.annotation)
        self.put("Data.cova", "#tags::Visible struct Data {};")
        self.put("main.cpp", "#include <Data.hpp>\nint main() { Data d; return !d.ui || !d.game; }")
        self.generate("--allow-annotations")
        self.build_run()

    def test_aliased_processor_base_and_exact_names(self):
        self.put("Rules.cpp", """namespace rules {
            using Worker = ::cova::Processor;
            class Assign final : public Worker {
            public:
                void process(cova::Context& ctx) override {
                    for (const auto& cls : ctx.classes("rules::Priority")) {
                        int value = cls.annotation("rules::Priority").get<int>(0);
                        if (cls.annotation("Priority").get<int>(0) != 3) ctx.error("ambiguous lookup");
                        ctx.addMember(cls.qualified, "int priority = " + std::to_string(value) + ";");
                    }
                }
            };
        }

        COVA_PROCESSOR(rules::Assign)""", self.annotation)
        self.put("Data.cova", "#Priority(3) #rules::Priority(11) struct Data {};")
        self.put("main.cpp", "#include <Data.hpp>\nint main() { return Data{}.priority != 11; }")
        self.generate("--allow-annotations")
        self.build_run()

    def test_abstract_processor_base_and_mixed_arguments(self):
        self.put("Rules.cpp", """struct ScaleProcessor : cova::Processor {
                virtual int multiplier() const = 0;
                void process(cova::Context& ctx) override {
                    for (const auto& cls : ctx.classes("Quantity")) {
                        const auto& args = cls.annotation("Quantity");
                        if (args.get<std::string>("unit") != "items") ctx.error("wrong unit");
                        int result = args.get<int>(0) * multiplier();
                        ctx.addMember(cls.qualified, "int result = " + std::to_string(result) + ";");
                    }
                }
            };
            struct Triple final : ScaleProcessor {
                int multiplier() const override { return 3; }
            };

        COVA_PROCESSOR(Triple)""", self.annotation)
        self.put("Data.cova", '#Quantity(14, unit = "items") struct Data {};')
        self.put("main.cpp", "#include <Data.hpp>\nint main() { return Data{}.result != 42; }")
        self.generate("--allow-annotations")
        self.build_run()

    def test_host_helper_methods_do_not_register_a_processor(self):
        self.put("Rules.cpp", """struct Helper {
                static int number() { return 17; }
                void process(cova::Context& ctx) { ctx.error("helper process called"); }
                void apply(const cova::Struct&, cova::Context& ctx) { ctx.error("helper apply called"); }
            };
            struct ExportNumber : cova::Processor {
                void process(cova::Context& ctx) override {
                    ctx.addUnit("Number", "int number() { return " + std::to_string(Helper::number()) + "; }");
                }
            };

        COVA_PROCESSOR(ExportNumber)""", self.annotation)
        self.put("Data.cova", "struct Data {};")
        self.put("main.cpp", "#include <Number.hpp>\nint main() { return number() != 17; }")
        self.generate("--allow-annotations")
        self.assertFalse(any("Helper" in path or "Rules" in path for path in self.outputs()))
        self.build_run()

    def test_tag_name_does_not_construct_helper_with_same_name(self):
        self.put("Rules.cpp", """struct Helper {
            Helper() = delete;
            void process(cova::Context& ctx) { ctx.error("unexpected helper"); }
        };
        struct Check : cova::Processor {
            void process(cova::Context& ctx) override {
                for (const auto& cls : ctx.classes("Helper")) {
                    int value = cls.annotation("Helper").get<int>("number");
                    ctx.addMember(cls.qualified, "int result = " + std::to_string(value) + ";");
                }
            }
        };

        COVA_PROCESSOR(Check)""", self.annotation)
        self.put("Data.cova", "#Helper(number = 8) struct Data {};")
        self.put("main.cpp", "#include <Data.hpp>\nint main() { return Data{}.result != 8; }")
        self.generate("--allow-annotations")
        self.build_run()

    def test_processor_dispatches_repeated_arguments_to_helper(self):
        self.put("Rules.cpp", """struct Accessor {
            static void generate(const cova::Field& f, cova::Context& ctx, const std::string& name) {
                ctx.addMember(f.owner, "public: int " + name + "() const { return " + f.name + "; }");
            }
        };
        struct GenerateAccessors : cova::Processor {
            void process(cova::Context& ctx) override {
                for (const auto& f : ctx.fields("Read"))
                    for (const auto& args : f.annotations("Read"))
                        Accessor::generate(f, ctx, args.get<std::string>(0));
            }
        };

        COVA_PROCESSOR(GenerateAccessors)""", self.annotation)
        self.put("Data.cova", 'class Data { #Read("read") #Read("alias") int value = 23; };')
        self.put("main.cpp", """#include <Data.hpp>
            int main() { Data d; return d.read() != 23 || d.alias() != 23; }""")
        self.generate("--allow-annotations")
        self.assertFalse((self.out / "host" / "batch0").exists())
        self.build_run()

    def test_cpp11_base_links_resolve_imports_scopes_and_late_declarations(self):
        # Children sort before parents. The same short name denotes different
        # types via a using declaration, a using directive and an absolute name.
        self.put("Actors.cova", """namespace game::npc {
            struct Hero : Character, virtual protected ::ui::Entity {};
            struct Relative : ui::Entity {};
        }""")
        self.put("Characters.cova", """namespace game {
            using engine::Entity;
            class Character : Entity {};
        }""")
        self.put("Icons.cova", """namespace tools {
            using namespace ui;
            struct Icon : Entity {};
        }""")
        self.put("Types.cova", """namespace game::ui { struct Entity {}; }
            namespace ui { struct Entity {}; }
            namespace engine {
                #Serializable struct Entity {
                    #Property int health = 100;
                    #Bind void tick() {}
                };
            }""")
        self.put("Inspect.cpp", """struct Inspect : cova::Processor {
            void process(cova::Context& ctx) override {
                auto get = [&](const std::string& key) -> const cova::Class* {
                    for (const auto& cls : ctx.classes()) if (cls.qualified == key) return &cls;
                    ctx.error("missing " + key);
                };
                const auto* hero = get("game::npc::Hero");
                auto check = [&](const cova::Base& b, const char* spelling, const char* type,
                                 const char* access, bool virt) {
                    if (b.spelling != spelling || b.name != get(type)->name ||
                        b.qualified != type || b.declaration != get(type) || b.declaration != ctx.findClass(type) ||
                        b.access != access || b.isVirtual != virt) ctx.error("wrong base " + b.name);
                };
                check(hero->bases.at(0), "Character", "game::Character", "public", false);
                check(hero->bases.at(1), "::ui::Entity", "ui::Entity", "protected", true);
                check(get("game::npc::Relative")->bases.at(0), "ui::Entity", "game::ui::Entity", "public", false);
                check(get("tools::Icon")->bases.at(0), "Entity", "ui::Entity", "public", false);
                const auto& root = hero->bases.at(0).declaration->bases.at(0);
                check(root, "Entity", "engine::Entity", "private", false);
                const auto& parent = *root.declaration;
                if (!parent.has("Serializable") || !parent.fields.at(0).has("Property") ||
                    !parent.methods.at(0).has("Bind")) ctx.error("lost inherited metadata");
                ctx.addMember(hero->qualified, "int initial = " + parent.fields.at(0).initializer + ";");
            }
        };

        COVA_PROCESSOR(Inspect)""", self.annotation)
        self.put("main.cpp", """#include <Actors.hpp>
            #include <Icons.hpp>
            #include <type_traits>
            static_assert(std::is_base_of<ui::Entity, tools::Icon>::value, "using directive");
            static_assert(std::is_base_of<game::ui::Entity, game::npc::Relative>::value, "relative name");
            static_assert(std::is_base_of<ui::Entity, game::npc::Hero>::value, "absolute name");
            static_assert(std::is_base_of<engine::Entity, game::npc::Hero>::value, "transitive base");
            int main() { return game::npc::Hero{}.initial != 100; }""")
        self.generate("--allow-annotations", "--host-std", "11")
        self.build_run(standard=11)

    def test_ambiguous_imported_base_rejected_before_processor_runs(self):
        self.put("Types.cova", """namespace ui { struct Entity {}; }
            namespace game { struct Entity {}; }""")
        self.put("Bad.cova", """using namespace ui;
            using namespace game;
            struct Bad : Entity {};""")
        self.put("Reject.cpp", """struct Reject : cova::Processor {
            void process(cova::Context& ctx) override { ctx.error("processor ran too early"); }
        };

        COVA_PROCESSOR(Reject)""", self.annotation)
        self.generate("--allow-annotations", "--host-std", "11", error="ambiguous")
        self.assertFalse(self.outputs())

    def test_base_spelling_reemission_and_aliases(self):
        self.put("Root.cova", "namespace engine { struct Entity {}; }")
        self.put("Types.cova", """namespace scene {
            using engine::Entity;
            using Actor = ::engine::Entity;
            typedef Actor Legacy;
            struct Local : Entity {};
            struct Relative : public engine::Entity {};
            struct Global : virtual ::engine::Entity {};
            struct Spaced : public ::engine  :: Entity {};
            struct Aliased : Actor {};
            struct Indirect : Legacy {};
        }""")
        self.put("Inspect.cpp", """struct Inspect : cova::Processor {
            void process(cova::Context& ctx) override {
                const auto* entity = ctx.findClass("::engine::Entity");
                if (!entity || ctx.findClass("Entity")) ctx.error("expected exact class lookup");
                const char* expected[] = {"Entity", "engine::Entity", "::engine::Entity",
                                          "::engine  :: Entity", "Actor", "Legacy"};
                int count = 0;
                for (const auto& cls : ctx.classes()) {
                    if (cls.bases.empty()) continue;
                    const auto& b = cls.bases.front();
                    if (count >= 6 || b.spelling != expected[count++] || b.declaration != entity ||
                        b.name != "Entity" || b.qualified != "engine::Entity")
                        ctx.error("lost base spelling or resolution for " + cls.name);
                    ctx.insertCpp(cls.bodyStart(), "using FromBase = " + b.spelling + ";");
                }
                if (count != 6) ctx.error("missing base");
                ctx.addUnit("Generated", "struct Extra : public ::engine::Entity {};");
            }
        };

        COVA_PROCESSOR(Inspect)""", self.annotation)
        self.put("main.cpp", """#include <Types.hpp>
            #include <Generated.hpp>
            #include <type_traits>
            static_assert(std::is_same<scene::Local::FromBase, engine::Entity>::value, "local");
            static_assert(std::is_same<scene::Aliased::FromBase, engine::Entity>::value, "alias");
            static_assert(std::is_same<scene::Spaced::FromBase, engine::Entity>::value, "spaces");
            static_assert(std::is_base_of<engine::Entity, Extra>::value, "generated");
            int main() {}""")
        self.generate("--allow-annotations", "--host-std", "11")
        self.build_run(standard=11)

    def test_base_lookup_does_not_capture_outer_native_homonym(self):
        self.put("Native.hpp", "#pragma once\nnamespace ext { struct Entity {}; }")
        self.put("Root.cova", "struct Entity {};")
        self.put("Child.cova", """#include(\"Native.hpp\")
            namespace game {
                using ext::Entity;
                struct Child : public Entity {};
            }""")
        self.put("Inspect.cpp", """struct Inspect : cova::Processor {
            void process(cova::Context& ctx) override {
                const auto& base = ctx.findClass("game::Child")->bases.at(0);
                if (base.spelling != "Entity" || !base.qualified.empty() || base.declaration)
                    ctx.error("attached the wrong Entity");
            }
        };

        COVA_PROCESSOR(Inspect)""", self.annotation)
        self.put("main.cpp", """#include <Root.hpp>
            #include <Child.hpp>
            #include <type_traits>
            static_assert(std::is_base_of<ext::Entity, game::Child>::value, "native");
            int main() {}""")
        self.generate("--allow-annotations", "--host-std", "11")
        self.build_run(standard=11)

    def test_base_cycle_rejected_before_processor_runs(self):
        self.put("Fail.cpp", """struct Reject : cova::Processor {
            void process(cova::Context& ctx) override { ctx.error("processor ran too early"); }
        };

        COVA_PROCESSOR(Reject)""", self.annotation)
        for source in ("struct A : A {};", "struct A : B {}; struct B : A {};"):
            self.put("Data.cova", source)
            self.generate("--allow-annotations", error="inheritance cycle")
            self.assertFalse(self.outputs())

    def test_type_ref_cross_file_fields_methods_and_functions(self):
        # The owner sorts before the target. Resolve actual spellings in the
        # owner's scope, then point every use at the same annotated declaration.
        self.put("Agent.cova", """namespace game {
            using engine::Entity;
            using Actor = engine::Entity;
            struct Agent : public Actor {
                Actor* target = nullptr;
                explicit Agent(Actor* ptr = nullptr) : target(ptr) {}
                ~Agent() {}
                #Bind virtual const Actor& select(const Actor& candidate) const override final {
                    return candidate;
                }
                static Entity* peek(Entity* value) { return value; }
            };
            #Bind auto choose(::engine::Entity& obj, unsigned long count = 0UL) -> ::engine::Entity& {
                return obj;
            }
        }""")
        self.put("Entity.cova", """namespace engine {
            #Serializable struct Entity {
                #Property int id = 11;
                virtual const Entity& select(const Entity& candidate) const { return candidate; }
            };
        }
        namespace ui { struct Entity {}; }""")
        self.put("Inspect.cpp", """struct Inspect : cova::Processor {
            void process(cova::Context& ctx) override {
                const auto* agent = ctx.findClass("game::Agent");
                const auto* entity = ctx.findClass("engine::Entity");
                if (!agent || !entity) ctx.error("missing declaration");
                auto check = [&](const cova::TypeRef& t, const char* source) {
                    if (t.spelling != source || t.name != "Entity" || t.qualified != "engine::Entity" ||
                        t.declaration != entity || !t.declaration->has("Serializable"))
                        ctx.error("wrong reference for " + std::string(source));
                };
                check(agent->bases.at(0), "Actor");
                auto plain = [](const cova::TypeRef& t) {
                    return !t.isConst && !t.isVolatile && !t.isPointer() && !t.isReference() &&
                           !t.isLValueReference && !t.isRValueReference &&
                           t.pointerDepth == 0 && t.pointers.empty();
                };
                if (!plain(agent->bases.at(0))) ctx.error("base qualifiers");
                const auto& field = agent->fields.at(0);
                check(field.type, "Actor*");
                if (field.initializer != "nullptr" || !field.type.isPointer() ||
                    field.type.pointerDepth != 1 || field.type.isReference()) ctx.error("pointer field");
                const auto& ctor = agent->methods.at(0);
                const auto& dtor = agent->methods.at(1);
                if (!ctor.isConstructor || ctor.isDestructor || !ctor.returnType.spelling.empty() ||
                    !dtor.isDestructor || dtor.isConstructor || !dtor.returnType.spelling.empty() ||
                    !dtor.parameters.empty() || !plain(ctor.returnType) || !plain(dtor.returnType))
                    ctx.error("special members");
                check(ctor.parameters.at(0).type, "Actor*");
                if (ctor.parameters.at(0).defaultValue != "nullptr" ||
                    !ctor.parameters.at(0).type.isPointer()) ctx.error("constructor parameter");
                const auto& method = agent->methods.at(2);
                if (!method.has("Bind") || !method.isConst || !method.isVirtual || !method.isOverride ||
                    !method.isFinal || method.isStatic || method.isConstructor || method.isDestructor)
                    ctx.error("method flags");
                check(method.returnType, "const Actor&");
                const cova::Parameter& arg = method.parameters.at(0);
                check(arg.type, "const Actor&");
                for (const auto* ref : {&method.returnType, &arg.type}) {
                    if (!ref->isConst || ref->isVolatile || ref->isPointer() || !ref->isReference() ||
                        !ref->isLValueReference || ref->isRValueReference) ctx.error("const lvalue");
                }
                if (arg.name != "candidate" || !arg.defaultValue.empty()) ctx.error("method argument");
                const auto& peek = agent->methods.at(3);
                if (!peek.isStatic || peek.isVirtual || peek.isConst) ctx.error("static flags");
                check(peek.returnType, "Entity*");
                check(peek.parameters.at(0).type, "Entity*");
                const auto& fn = ctx.functions().at(0);
                if (!fn.has("Bind") || fn.qualified != "game::choose" || fn.parameters.size() != 2)
                    ctx.error("function metadata");
                check(fn.returnType, "::engine::Entity&");
                check(fn.parameters.at(0).type, "::engine::Entity&");
                if (!fn.returnType.isLValueReference || fn.returnType.isConst ||
                    !fn.parameters.at(0).type.isLValueReference || !plain(fn.parameters.at(1).type))
                    ctx.error("free function qualifiers");
                const auto& count = fn.parameters.at(1);
                if (count.name != "count" || count.type.spelling != "unsigned long" ||
                    count.type.declaration || count.defaultValue != "0UL") ctx.error("builtin parameter");
                const auto& prop = arg.type.declaration->fields.at(0);
                if (!prop.has("Property")) ctx.error("lost target annotations");
                ctx.addMember(agent->qualified, "int initial = " + prop.initializer + ";");
            }
        };

        COVA_PROCESSOR(Inspect)""", self.annotation)
        self.put("main.cpp", """#include <Agent.hpp>
            int main() {
                engine::Entity e;
                game::Agent a(&e);
                return a.initial != 11 || &a.select(e) != &e || a.peek(a.target) != &game::choose(e);
            }""")
        self.generate("--allow-annotations", "--host-std", "11")
        self.build_run(standard=11)

    def test_type_ref_parameters_and_qualifiers(self):
        self.put("Token.cova", "namespace data { struct Token {}; }")
        self.put("Box.cova", """#include(\"utility\")
            struct Box {
                const volatile data::Token** pair = nullptr;
                data::Token* const fixed = nullptr;
                std::pair<data::Token, int> wrapped;
                const data::Token* readonly = nullptr;
                data::Token const* volatile* const chain = nullptr;
                std::pair<const data::Token*, volatile int*> inner;
                std::pair<const data::Token*, volatile int*>* const outer = nullptr;
                void accept(data::Token&&, const volatile data::Token* const& input, unsigned long,
                            std::pair<int, int> range = std::pair<int, int>{1, 2},
                            int n = std::make_pair(3, 4).second) {}
                auto tail() const -> data::Token* { return nullptr; }
                bool empty(void) const { return true; }
            };""")
        self.put("Inspect.cpp", """struct Inspect : cova::Processor {
            void process(cova::Context& ctx) override {
                const auto* token = ctx.findClass("data::Token");
                const auto* box = ctx.findClass("Box");
                if (!token || !box) ctx.error("missing class");
                auto check = [&](const cova::TypeRef& t, const char* source) {
                    if (t.spelling != source || t.name != "Token" || t.qualified != "data::Token" ||
                        t.declaration != token) ctx.error("wrong reference for " + std::string(source));
                };
                const auto& pair = box->fields.at(0).type;
                const auto& fixed = box->fields.at(1).type;
                const auto& readonly = box->fields.at(3).type;
                const auto& chain = box->fields.at(4).type;
                check(pair, "const volatile data::Token**");
                check(fixed, "data::Token* const");
                check(readonly, "const data::Token*");
                check(chain, "data::Token const* volatile* const");
                if (!pair.isConst || !pair.isVolatile || pair.pointerDepth != 2 ||
                    pair.pointers.size() != 2) ctx.error("cv-qualified object");
                for (const auto& ptr : pair.pointers)
                    if (ptr.isConst || ptr.isVolatile) ctx.error("unexpected pointer qualifier");
                if (fixed.isConst || !fixed.pointers.at(0).isConst || !readonly.isConst ||
                    readonly.pointers.at(0).isConst) ctx.error("pointer const vs object const");
                if (!chain.isConst || chain.isVolatile || chain.pointerDepth != 2 ||
                    !chain.pointers.at(0).isVolatile || chain.pointers.at(0).isConst ||
                    chain.pointers.at(1).isVolatile || !chain.pointers.at(1).isConst)
                    ctx.error("pointer order must be inner to outer");
                const auto& wrapped = box->fields.at(2).type;
                if (wrapped.declaration || wrapped.spelling != "std::pair<data::Token, int>")
                    ctx.error("template must not resolve to its argument");
                const auto& inner = box->fields.at(5).type;
                const auto& outer = box->fields.at(6).type;
                if (inner.isPointer() || inner.isConst || inner.isVolatile || inner.declaration ||
                    outer.pointerDepth != 1 || !outer.pointers.at(0).isConst || outer.isConst ||
                    outer.isVolatile || outer.declaration || outer.spelling != inner.spelling + "* const")
                    ctx.error("template argument qualifiers leaked into outer type");
                const auto& accept = box->methods.at(0);
                const auto& p = accept.parameters;
                if (accept.isConst || accept.returnType.spelling != "void" ||
                    accept.returnType.declaration || p.size() != 5) ctx.error("method signature");
                if (!p[0].name.empty() || p[1].name != "input") ctx.error("parameter names");
                check(p[0].type, "data::Token&&");
                check(p[1].type, "const volatile data::Token* const&");
                if (!p[0].type.isReference() || !p[0].type.isRValueReference ||
                    p[0].type.isLValueReference || p[0].type.isPointer()) ctx.error("rvalue qualifier");
                if (!p[1].type.isLValueReference || !p[1].type.isConst || !p[1].type.isVolatile ||
                    !p[1].type.isPointer() || !p[1].type.pointers.at(0).isConst)
                    ctx.error("reference to const pointer");
                if (!p[2].name.empty() || p[2].type.spelling != "unsigned long")
                    ctx.error("unnamed builtin");
                if (p[3].name != "range" || p[3].type.spelling != "std::pair<int, int>" ||
                    p[3].defaultValue != "std::pair<int, int>{1, 2}" ||
                    p[4].name != "n" || p[4].defaultValue != "std::make_pair(3, 4).second")
                    ctx.error("commas in parameter types or defaults");
                const auto& tail = box->methods.at(1);
                if (!tail.isConst || tail.returnType.isConst || !tail.returnType.isPointer())
                    ctx.error("method const leaked into trailing return type");
                check(tail.returnType, "data::Token*");
                if (!box->methods.at(2).parameters.empty()) ctx.error("void parameter list");
            }
        };

        COVA_PROCESSOR(Inspect)""", self.annotation)
        self.put("main.cpp", """#include <Box.hpp>
            int main() {
                Box box;
                box.accept(data::Token{}, nullptr, 0);
                return !box.empty() || box.tail() != nullptr;
            }""")
        self.generate("--allow-annotations", "--host-std", "11")
        self.build_run(standard=11)

    def test_type_ref_mutual_links_and_comparison_default(self):
        self.put("A.cova", """namespace game {
            struct A {
                B* peer = nullptr;
                int eval(bool low = 1 < 2, int count = 7) const { return low ? count : 0; }
                int read(const int data[]) { return data[0]; }
            };
        }""")
        self.put("B.cova", """namespace game { struct B { const A* peer = nullptr; }; }""")
        self.put("Check.cpp", """struct Check : cova::Processor {
            void process(cova::Context& ctx) override {
                const auto* a = ctx.findClass("game::A");
                const auto* b = ctx.findClass("game::B");
                if (!a || !b || a->fields.at(0).type.declaration != b ||
                    b->fields.at(0).type.declaration != a) ctx.error("broken peer links");
                const auto& params = a->methods.at(0).parameters;
                if (params.size() != 2 || params.at(0).defaultValue != "1 < 2" ||
                    params.at(1).defaultValue != "7") ctx.error("comparison consumed another parameter");
                const auto& data = a->methods.at(1).parameters.at(0);
                if (data.name != "data" || data.type.spelling != "const int[]") ctx.error("array argument");
            }
        };

        COVA_PROCESSOR(Check)""", self.annotation)
        self.put("main.cpp", """#include <A.hpp>
            #include <B.hpp>
            int main() {
                game::A a;
                int data[] = {7};
                return a.eval() != a.read(data) || a.eval(false, 2) != 0;
            }""")
        self.generate("--allow-annotations", "--host-std", "11")
        self.build_run(standard=11)

    def test_field_specifiers_bit_width_and_array_dimensions(self):
        self.put("Grid.cova", """struct Cell { int n = 7; };
            struct Grid {
                static constexpr int columns = 3;
                inline static thread_local int offset = 1;
                mutable unsigned seen : 1 + 2 = 3;
                const Cell* const data[2][columns + 1] = {};
                int count = []() mutable { static constexpr int n = 9; return n; }();
                int read(const int rows[][3], int [2][4] = nullptr) const {
                    return rows[0][0] + offset;
                }
            };""")
        self.put("Inspect.cpp", """struct Inspect : cova::Processor {
            void process(cova::Context& ctx) override {
                const auto* grid = ctx.findClass("Grid");
                if (!grid || grid->fields.size() != 5) ctx.error("lost fields");
                const auto& columns = grid->fields.at(0);
                const auto& offset = grid->fields.at(1);
                const auto& bits = grid->fields.at(2);
                if (!columns.isStatic || !columns.isConstexpr || columns.isInline ||
                    columns.type.spelling != "int" || columns.type.isConst) ctx.error("constexpr field");
                if (!offset.isStatic || !offset.isInline || !offset.isThreadLocal ||
                    offset.isConstexpr || offset.type.spelling != "int") ctx.error("thread local");
                if (bits.name != "seen" || bits.bitWidth != "1 + 2" || bits.initializer != "3" ||
                    !bits.isMutable || bits.isStatic || bits.type.spelling != "unsigned")
                    ctx.error("named bit field");
                const auto& data = grid->fields.at(3).type;
                if (!data.isArray || data.arrayDimensions != std::vector<std::string>{"2", "columns + 1"} ||
                    !data.isConst || data.pointerDepth != 1 || !data.pointers.at(0).isConst ||
                    data.declaration != ctx.findClass("Cell")) ctx.error("array of const pointers");
                const auto& count = grid->fields.at(4);
                if (count.isStatic || count.isMutable || count.isInline || count.isThreadLocal ||
                    count.isConstexpr || !count.bitWidth.empty() || count.type.isArray ||
                    !count.type.arrayDimensions.empty()) ctx.error("initializer leaked into field flags");
                const auto& p = grid->methods.at(0).parameters;
                if (p.at(0).name != "rows" || !p[0].type.isArray || !p[0].type.isConst ||
                    p[0].type.arrayDimensions != std::vector<std::string>{"", "3"} ||
                    !p.at(1).name.empty() || !p[1].type.isArray || p[1].defaultValue != "nullptr" ||
                    p[1].type.arrayDimensions != std::vector<std::string>{"2", "4"})
                    ctx.error("array parameters");
            }
        };

        COVA_PROCESSOR(Inspect)""", self.annotation)
        self.put("main.cpp", """#include <Grid.hpp>
            int main() {
                const Grid grid;
                int rows[1][3] = {{8}};
                return grid.seen != 3 || grid.data[1][3] != nullptr || grid.read(rows) != grid.count;
            }""")
        self.generate("--allow-annotations", "--host-std", "11")
        self.build_run(standard=20)

    def test_method_and_free_function_written_specifiers(self):
        self.put("Score.cova", """struct Source {
                virtual int value() const volatile & noexcept = 0;
            };
            struct Score {
                int n = 4;
                Score() = default;
                explicit(false) Score(int value) noexcept : n(value) {}
                Score(const Score&) = delete;
                inline constexpr int read() const & noexcept(false) { return n; }
                static consteval int limit() { return 10; }
                int take() && noexcept(sizeof(int) > 0) { return n; }
                auto view() -> const volatile int& { static constexpr int x = 1; return n; }
            };
            inline constexpr int add(int x) noexcept { return x + 1; }
            consteval int maxScore() { return Score::limit(); }
            void reject(int) = delete;""")
        self.put("Inspect.cpp", """struct Inspect : cova::Processor {
            void process(cova::Context& ctx) override {
                const auto* source = ctx.findClass("Source");
                const auto* score = ctx.findClass("Score");
                if (!source || !score) ctx.error("missing classes");
                const auto& pure = source->methods.at(0);
                if (!pure.isPureVirtual || !pure.isVirtual || !pure.isConst || !pure.isVolatile ||
                    !pure.isLValueQualified || pure.isRValueQualified || !pure.isNoexcept ||
                    !pure.noexceptExpression.empty()) ctx.error("pure virtual");
                const auto& m = score->methods;
                if (!m.at(0).isDefaulted || m[0].isDeleted || m[0].isExplicit ||
                    !m.at(1).isExplicit || m[1].explicitExpression != "false" ||
                    !m[1].isNoexcept || !m.at(2).isDeleted ||
                    m[2].isDefaulted || m[2].isLValueQualified) ctx.error("special members");
                const auto& read = m.at(3);
                if (!read.isInline || !read.isConstexpr || !read.isLValueQualified || !read.isNoexcept ||
                    read.noexceptExpression != "false" || read.isPureVirtual) ctx.error("read");
                if (!m.at(4).isConsteval || m[4].isConstexpr || m[4].isInline || !m[4].isStatic ||
                    !m.at(5).isRValueQualified || m[5].isLValueQualified || !m[5].isNoexcept ||
                    m[5].noexceptExpression != "sizeof(int) > 0") ctx.error("take or limit");
                const auto& view = m.at(6);
                if (view.isVolatile || view.isConst || view.isLValueQualified || view.isStatic ||
                    view.isConstexpr || !view.returnType.isVolatile || !view.returnType.isConst ||
                    !view.returnType.isLValueReference) ctx.error("return type or body leaked");
                const auto& f = ctx.functions();
                if (!f.at(0).isInline || !f[0].isConstexpr || !f[0].isNoexcept || f[0].isConsteval ||
                    !f.at(1).isConsteval || f[1].isNoexcept || !f.at(2).isDeleted || f[2].isDefaulted)
                    ctx.error("free function specifiers");
            }
        };

        COVA_PROCESSOR(Inspect)""", self.annotation)
        self.put("main.cpp", """#include <Score.hpp>
            int main() {
                Score s;
                return s.view() != 4 || s.read() != 4 || add(Score(9).take()) != maxScore();
            }""")
        self.generate("--allow-annotations", "--host-std", "11")
        self.build_run(standard=20)

    def test_grouped_declarators_and_aliases_are_not_methods(self):
        self.put("Slots.cova", """struct Item {
                int n = 3;
                int get(int i) const { return n + i; }
            };
            typedef int (*Callback)(int);
            typedef const Item* View;
            using ReadOnly = View;
            struct Slots {
                unsigned : 0;
                #Slot int (*callback)(int) = nullptr;
                int (Item::*read)(int) const = &Item::get;
                int Item::*field = &Item::n;
                int (*page)[4] = nullptr;
                int (*table[2])(int) = {};
                Callback old = nullptr;
                ReadOnly item = nullptr;
                int call(const int (&row)[4], int (*fn)(int), int (*)(int) = nullptr) const {
                    return fn(row[0]);
                }
                explicit operator bool() const noexcept { return callback != nullptr; }
                int operator()(int x) const { return callback(x); }
            };""")
        self.put("Check.cpp", """struct Check : cova::Processor {
            void process(cova::Context& ctx) override {
                const auto& s = *ctx.findClass("Slots");
                if (s.fields.size() != 7 || s.methods.size() != 3) ctx.error("wrong member kind");
                auto check = [&](int i, const char* name, const char* spelling) {
                    const auto& f = s.fields.at(i);
                    if (f.name != name || f.type.spelling != spelling || !f.type.isPartial ||
                        f.type.declaration || (i < 5 && f.type.pointerDepth != 1))
                        ctx.error(f.name + " incorrectly parsed as " + f.type.spelling);
                };
                check(0, "callback", "int (*)(int)");
                check(1, "read", "int (Item::*)(int) const");
                check(2, "field", "int Item::*");
                check(3, "page", "int (*)[4]");
                check(4, "table", "int (*[2])(int)");
                check(5, "old", "Callback");
                check(6, "item", "ReadOnly");
                if (!s.fields[0].has("Slot") || s.fields[0].initializer != "nullptr" ||
                    s.fields[3].type.arrayDimensions.at(0) != "4" ||
                    s.fields[4].type.arrayDimensions.at(0) != "2") ctx.error("group syntax");
                const auto& p = s.methods[0].parameters;
                if (p.at(0).name != "row" || p[0].type.spelling != "const int (&)[4]" ||
                    !p[0].type.isLValueReference || !p[0].type.isConst || !p[0].type.isArray ||
                    p.at(1).name != "fn" || !p[1].type.isPartial || !p.at(2).name.empty() ||
                    p[2].type.spelling != "int (*)(int)" || p[2].defaultValue != "nullptr")
                    ctx.error("nested arguments");
                if (s.methods[1].name != "operator bool" || !s.methods[1].isExplicit ||
                    !s.methods[1].isNoexcept || s.methods[1].returnType.spelling != "bool" ||
                    !s.methods[1].explicitExpression.empty() ||
                    s.methods[2].name != "operator()") ctx.error("operator metadata");
            }
        };

        COVA_PROCESSOR(Check)""", self.annotation)
        self.put("main.cpp", """#include <Slots.hpp>
            int next(int value) { return value + 1; }
            int main() {
                Item a;
                Slots s;
                int row[4] = {4};
                s.callback = next;
                return !s || s(2) != a.*s.field || s.call(row, next) != (a.*s.read)(2);
            }""")
        self.generate("--allow-annotations", "--host-std", "11")
        self.build_run(standard=11)

    def test_member_pointer_declarators_do_not_require_complete_class(self):
        self.put("Slots.cova", """struct Slots {
            int Item::*field = nullptr;
            int (Item::*read)() const = nullptr;
            Item (*create)() = nullptr;
        };""")
        self.put("Item.cova", """struct Item {
            Slots slots;
            int n = 7;
            int get() const { return n; }
        };""")
        self.put("main.cpp", """#include <Item.hpp>
            int main() {
                Item a;
                a.slots.field = &Item::n;
                a.slots.read = &Item::get;
                return a.*a.slots.field != (a.*a.slots.read)();
            }""")
        self.generate()
        self.build_run(standard=11)

    def test_partial_trailing_declarators_and_class_local_alias(self):
        self.put("Access.cova", """struct Item {};
            struct Ptr {};
            struct Access {
                using Ptr = const Item*;
                Ptr local = nullptr;
                auto entries() const & noexcept -> const Item (&)[3] {
                    static Item items[3];
                    return items;
                }
                auto create() -> int(*)(int) noexcept { return nullptr; }
            };""")
        self.put("Inspect.cpp", """struct Inspect : cova::Processor {
            void process(cova::Context& ctx) override {
                const auto& a = *ctx.findClass("Access");
                const auto& local = a.fields.at(0).type;
                if (!local.isPartial || local.declaration || local.spelling != "Ptr")
                    ctx.error("local alias resolved to unrelated class");
                const auto& view = a.methods.at(0);
                const auto& arr = view.returnType;
                if (!arr.isArray || !arr.isLValueReference || !arr.isConst || !arr.isPartial ||
                    arr.declaration != ctx.findClass("Item") || arr.arrayDimensions.at(0) != "3" ||
                    arr.spelling != "const Item (&)[3]" || !view.isLValueQualified || !view.isNoexcept)
                    ctx.error("trailing reference to array");
                const auto& make = a.methods.at(1);
                const auto& cb = make.returnType;
                if (make.isNoexcept || cb.pointerDepth != 1 || !cb.isPartial || cb.declaration ||
                    cb.spelling != "int(*)(int) noexcept") ctx.error("trailing callback");
            }
        };

        COVA_PROCESSOR(Inspect)""", self.annotation)
        self.put("main.cpp", """#include <Access.hpp>
            int main() {
                Access a;
                return a.create() != nullptr || sizeof(a.entries()) != 3 * sizeof(Item);
            }""")
        self.generate("--allow-annotations", "--host-std", "11")
        self.build_run(standard=20)

    def test_multiple_declarators_never_hide_fields(self):
        self.put("Data.cova", """
            struct Data {
                int x, y;
                int a = 1, b = 2;
                int c{1}, d{2};
                int (*f)(int), (*g)(int);
                bool u = 1 < 2, v = true;
                int *ptr = nullptr, value = 3, array[2] = {4,5};
            };
            int counter = 1, other = 2;
        """)
        self.generate(error="one entity")
        self.put("Data.cova", """
            struct Data {
                int x; int y;
                int a = 1; int b = 2;
                int c{1}; int d{2};
                int (*f)(int); int (*g)(int);
                bool u = 1 < 2; bool v = true;
                int *ptr = nullptr; int value = 3; int array[2] = {4,5};
            };
            int counter = 1; int other = 2;
        """)
        self.put("main.cpp", """#include <Data.hpp>
            int main() {
                Data d{};
                return d.a+d.b+d.c+d.d != 6 || d.ptr || d.value != 3 ||
                       d.array[1] != 5 || !d.u || !d.v || counter+other != 3;
            }""")
        self.generate()
        self.build_run()
        self.put("Bad.cova", "struct Data { int (*factory())(int); };")
        self.generate(error="nested declarator")

    def test_type_ref_written_qualifiers_on_typedef_uses(self):
        self.put("Data.cova", """#include(\"vector\")
            namespace engine { struct Data {}; }
            typedef engine::Data Alias;
            using Other = Alias;
            struct Holder {
                Alias const* const data = nullptr;
                std::vector<std::vector<Alias*>> const& view(
                    std::vector<std::vector<Alias*>> const& input) { return input; }
                const Other* const& get() const { return data; }
                decltype(sizeof(const Alias*)) bytes = 0;
            };""")
        self.put("Check.cpp", """struct Check : cova::Processor {
            void process(cova::Context& ctx) override {
                const auto* data = ctx.findClass("engine::Data");
                const auto* cls = ctx.findClass("Holder");
                if (!data || !cls) ctx.error("missing records");
                const auto& ptr = cls->fields.at(0).type;
                if (ptr.declaration != data || ptr.spelling != "Alias const* const" ||
                    !ptr.isConst || ptr.pointerDepth != 1 || !ptr.pointers.at(0).isConst ||
                    ptr.isReference()) ctx.error("typedef use");
                const auto& result = cls->methods.at(1).returnType;
                if (result.declaration != data || result.spelling != "const Other* const&" ||
                    !result.isConst || !result.isLValueReference || result.pointerDepth != 1 ||
                    !result.pointers.at(0).isConst) ctx.error("alias chain");
                const auto& wrapper = cls->methods.at(0).returnType;
                if (wrapper.declaration || !wrapper.isConst || !wrapper.isLValueReference ||
                    wrapper.isPointer()) ctx.error("nested arguments leaked");
                const auto& opaque = cls->fields.at(1).type;
                if (opaque.declaration || opaque.isConst || opaque.isPointer())
                    ctx.error("decltype tokens leaked");
            }
        };

        COVA_PROCESSOR(Check)""", self.annotation)
        self.put("main.cpp", """#include <Data.hpp>
            int main() { Holder h; return h.get() != nullptr; }""")
        self.generate("--allow-annotations", "--host-std", "11")
        self.build_run(standard=11)

// Regression: Processor is a public, one-parameter class template.
namespace cova { template<class T> struct Processor; }
#include <annotation.hpp>
#include <detail/builtins.hpp>
#include <algorithm>
#include <map>
#include <tuple>
namespace getter_fixture {
#include "../src/annotation/Getter.cpp"
}
namespace batch_fixture {
#include "../examples/batch/src/annotation/Batch.cpp"
}
using getter_fixture::GetterProcessor;
using batch_fixture::GenerateCount;
using batch_fixture::GenerateUpdate;
#include <iterator>
#include <stdexcept>
#include <type_traits>
#include <utility>

static_assert(std::is_same<cova::annotation, cova::Annotation>::value, "one dictionary type");
static_assert(std::is_base_of<cova::Processor<GenerateUpdate>, GenerateUpdate>::value, "processor base");
static_assert(std::is_base_of<cova::TypeRef, cova::Base>::value, "base carries a type reference");
static_assert(std::is_same<decltype(cova::TypeRef::declaration), const cova::Class*>::value,
              "type references expose read-only declarations");
static_assert(std::is_same<decltype(std::declval<const cova::Field&>().annotation("Getter")),
                           const cova::Annotation&>::value, "annotation lookup returns a dictionary reference");

namespace {
using cova::detail::registerType;
struct Abstract : cova::ProcessorBase {};
struct Helper {
    Helper() = delete;
    void process(cova::Context&);
};
#if __cplusplus >= 201402L || (defined(_MSVC_LANG) && _MSVC_LANG >= 201402L)
static_assert(std::is_final<cova::Annotation>::value, "annotation dictionaries are concrete values");
#endif
static_assert(!registerType<cova::Annotation>(), "a dictionary must not be registered as a processor");
static_assert(registerType<GetterProcessor>(), "GetterProcessor");
static_assert(!registerType<Abstract>(), "abstract processor");
static_assert(!registerType<Helper>(), "unrelated type");
static_assert(registerType<GenerateCount>(), "GenerateCount");

bool unqualifiedValue(const cova::TypeRef& type) {
    return !type.isConst && !type.isVolatile && type.pointers.empty() &&
           type.pointerDepth == 0 && !type.isPointer() && !type.isReference() &&
           !type.isLValueReference && !type.isRValueReference &&
           !type.isArray && type.arrayDimensions.empty() && !type.isPartial;
}

bool declarationInfo() {
    cova::Snapshot snapshot;
    snapshot.types.emplace_back();
    auto& cls = snapshot.types.back();
    cls.qualified = cls.name = "Point";
    cls.fields.emplace_back();
    auto& field = cls.fields.back();
    if (field.isStatic || field.isMutable || field.isConstexpr || field.isInline ||
        field.isThreadLocal || !field.bitWidth.empty()) return false;
    field.type = cova::TypeRef("unsigned", "unsigned", "");
    field.isMutable = true;
    field.bitWidth = "1 + 2";

    cls.methods.emplace_back();
    auto& method = cls.methods.back();
    if (method.isInline || method.isExplicit || !method.explicitExpression.empty() ||
        method.isConstexpr || method.isConsteval ||
        method.isNoexcept || !method.noexceptExpression.empty() || method.isVolatile ||
        method.isPureVirtual || method.isDeleted || method.isDefaulted ||
        method.isLValueQualified || method.isRValueQualified) return false;
    method.isLValueQualified = method.isVolatile = true;
    method.isNoexcept = true;
    method.noexceptExpression = "false";
    method.parameters.push_back({"points", cova::TypeRef("Point[][2 + 1]", "Point", "Point"), ""});
    auto& array = method.parameters.back().type;
    array.arrayDimensions = {"", "2 + 1"};
    snapshot.functions.emplace_back();
    auto& fn = snapshot.functions.back();
    fn.isInline = fn.isNoexcept = true;
    fn.returnType = cova::TypeRef("Handle", "Handle", "");
    fn.returnType.isPartial = true;
    snapshot.linkTypes();
    if (!array.isArray || array.declaration != &cls || array.isPointer()) return false;

    cova::Snapshot copy(snapshot);
    auto& cloned = copy.types.front();
    auto& m = cloned.methods.front();
    auto& arg = m.parameters.front().type;
    const auto& f = copy.functions.front();
    if (!cloned.fields.front().isMutable || cloned.fields.front().bitWidth != "1 + 2" ||
        !m.isLValueQualified || !m.isVolatile || !m.isNoexcept || m.noexceptExpression != "false" ||
        !arg.isArray || arg.arrayDimensions != array.arrayDimensions || arg.declaration != &cloned ||
        !f.isInline || !f.isNoexcept || !f.noexceptExpression.empty() || !f.returnType.isPartial)
        return false;
    arg.arrayDimensions.clear();
    arg.spelling = "Point";
    copy.linkTypes();
    return !arg.isArray && array.isArray && array.arrayDimensions.size() == 2;
}

template<class T, class Range>
std::ptrdiff_t countRefs(Range&& range) {
    using Ref = decltype(*range.begin());
    static_assert(std::is_same<Ref, const T&>::value, "SDK queries must yield const references");
    return std::distance(range.begin(), range.end());
}
} // namespace

struct NeverConstructed final : cova::Processor<NeverConstructed> {
    NeverConstructed() { throw std::runtime_error("registration constructed an instance"); }
    void process(cova::Context&) override {}
};
static_assert(std::is_base_of<cova::Processor<cova::detail::IncludeProcessor>,
                              cova::detail::IncludeProcessor>::value, "shared processor base");

int main() {
    const auto entries = cova::detail::processorList();
    const auto present = [&](void (*callback)(cova::Context&)) {
        return std::count_if(entries.begin(), entries.end(), [&](const cova::detail::ProcessorEntry& item) {
            return item.invoke == callback;
        }) == 1;
    };
    if (!present(&cova::detail::invokeProcessor<cova::detail::IncludeProcessor>) ||
        !present(&cova::detail::invokeProcessor<NeverConstructed>) ||
        !present(&cova::detail::invokeProcessor<GetterProcessor>)) return 90;

    if (!unqualifiedValue(cova::TypeRef{})) return 16;
    if (!declarationInfo()) return 21;
    cova::Snapshot snapshot;
    // Flattening must skip empty member lists at the beginning, middle and end.
    snapshot.types.emplace_back();
    cova::Class type;
    type.qualified = type.name = "Example";
    type.addAnnotation("Component").add("frame");
    cova::Method method;
    method.access = "public";
    method.name = "tick";
    method.returnType = cova::TypeRef("void", "void", "");
    method.parameters.push_back({"next", cova::TypeRef("Other*", "Other", "Other"), "nullptr"});
    method.parameters.back().type.pointers.emplace_back(false, false);
    method.addAnnotation("Update").set("order", 10);
    type.methods.push_back(method);
    cova::Field field;
    field.owner = type.qualified;
    field.type = cova::TypeRef("int", "int", "");
    field.name = "score";
    char label[] = "getScore";
    field.addAnnotation("Getter").add(label);
    label[0] = 'X'; // String parameters must keep their original contents.
    field.addAnnotation("Note").add(7).set("level", 4);
    field.addAnnotation("Getter").add("readScore");
    type.fields.push_back(field);
    snapshot.types.push_back(type);
    snapshot.types.emplace_back();

    // Unmarked members in another type appear only in the unfiltered views.
    cova::Class other;
    other.qualified = other.name = "Other";
    other.fields.emplace_back();
    other.fields.back().name = "value";
    auto& value = other.fields.back().type;
    value = cova::TypeRef("const Example* volatile* const", "Example", "Example");
    value.isConst = true;
    value.pointers.emplace_back(false, true); // Inner pointer is volatile.
    value.pointers.emplace_back(true, false); // Outer pointer is const.
    other.methods.emplace_back();
    other.methods.back().name = "reset";
    other.methods.back().returnType = cova::TypeRef("Other&", "Other", "Other");
    other.methods.back().returnType.isLValueReference = true;
    snapshot.types.push_back(other);
    snapshot.types.emplace_back();

    snapshot.functions.emplace_back();
    snapshot.functions.emplace_back();
    snapshot.functions.back().name = "step";
    snapshot.functions.back().addAnnotation("Update");
    snapshot.functions.back().returnType = cova::TypeRef("Example", "Example", "Example");
    snapshot.functions.back().parameters.push_back({"", cova::TypeRef("Other&&", "Other", "Other"), ""});
    snapshot.functions.back().parameters.back().type.isRValueReference = true;

    // Link after all records exist. A derived class can precede its parent.
    snapshot.types[1].bases.emplace_back("::Other", "Other", "Other", "public", true);
    snapshot.types[1].bases.emplace_back("ext::Node", "Node", "", "private", false);
    snapshot.linkTypes();
    cova::Context ctx("native SDK test", snapshot);
    const auto& base = ctx.findClass("Example")->bases.at(0);
    if (base.declaration != &snapshot.types[3] || base.declaration != ctx.findClass("::Other") ||
        base.spelling != "::Other" || base.name != "Other" || base.qualified != "Other" ||
        base.access != "public" || !base.isVirtual || snapshot.types[1].bases[1].declaration ||
        ctx.findClass("ext::Node") || ctx.findClass("")) return 10;
    cova::Snapshot copy(snapshot);
    cova::Snapshot assigned;
    assigned = snapshot;
    cova::Snapshot moved(std::move(assigned));
    for (const auto* clone : {&snapshot, &copy, &moved}) {
        const auto* instance = &clone->types[1];
        const auto* parent = &clone->types[3];
        const auto& edge = clone->types[1].bases[0];
        if (edge.declaration != parent || (clone != &snapshot && edge.declaration == base.declaration) ||
            edge.declaration != clone->findClass("Other")) return 11;
        const auto& ref = parent->fields[0].type;
        if (ref.declaration != instance || ref.spelling != "const Example* volatile* const" ||
            ref.name != "Example" || ref.qualified != "Example") return 12;
        if (!ref.isConst || ref.isVolatile || !ref.isPointer() || ref.isReference() ||
            ref.pointerDepth != 2 || ref.pointers.size() != 2 ||
            ref.pointers[0].isConst || !ref.pointers[0].isVolatile ||
            !ref.pointers[1].isConst || ref.pointers[1].isVolatile) return 17;
        const auto& tick = instance->methods[0];
        if (tick.returnType.name != "void" || tick.returnType.declaration ||
            tick.parameters[0].type.declaration != parent || tick.parameters[0].type.spelling != "Other*" ||
            tick.parameters[0].defaultValue != "nullptr" || instance->fields[0].type.declaration) return 13;
        const auto& next = tick.parameters[0].type;
        if (!unqualifiedValue(edge) || !unqualifiedValue(tick.returnType) || !next.isPointer() ||
            next.pointerDepth != 1 || next.pointers.size() != 1 ||
            next.pointers[0].isConst || next.pointers[0].isVolatile) return 18;
        const auto& reset = parent->methods[0].returnType;
        const auto& step = clone->functions.back();
        if (reset.spelling != "Other&" || reset.declaration != parent ||
            step.returnType.declaration != instance || step.parameters[0].type.declaration != parent ||
            step.parameters[0].type.spelling != "Other&&" || !step.parameters[0].name.empty()) return 14;
        const auto& arg = step.parameters[0].type;
        if (!reset.isReference() || !reset.isLValueReference || reset.isRValueReference || reset.isPointer() ||
            !arg.isReference() || arg.isLValueReference || !arg.isRValueReference || arg.isPointer()) return 19;
    }
    // Editing the copy must update its cached depth without changing the source.
    auto& edited = copy.types[3].fields[0].type;
    edited.spelling = "volatile Example* volatile&";
    edited.isConst = false;
    edited.isVolatile = true;
    edited.pointers.pop_back();
    edited.isLValueReference = true;
    copy.linkTypes();
    if (edited.pointerDepth != 1 || !edited.isPointer() || !edited.isReference() ||
        !edited.isVolatile || edited.isConst || !edited.pointers[0].isVolatile ||
        edited.declaration != &copy.types[1] || snapshot.types[3].fields[0].type.pointers.size() != 2)
        return 20;
    // Relinking after native edits must clear stale links, even via the old entry point.
    copy.types[3].fields[0].type = cova::TypeRef("int", "int", "");
    copy.functions.back().returnType.qualified.clear();
    copy.linkBases();
    if (copy.functions.back().returnType.declaration || edited.declaration || !unqualifiedValue(edited))
        return 15;
    if (countRefs<cova::Field>(ctx.fields()) != 2 || countRefs<cova::Method>(ctx.methods()) != 2 ||
        countRefs<cova::Field>(ctx.fields("Getter")) != 1 || countRefs<cova::Method>(ctx.methods("Update")) != 1 ||
        countRefs<cova::Class>(ctx.classes("Component")) != 1 ||
        countRefs<cova::Function>(ctx.functions("Update")) != 1 ||
        countRefs<cova::Field>(ctx.fields("Ignore")) != 0)
        return 1;

    const auto& original = snapshot.types[1];
    const auto& score = original.fields.front();
    if (&*ctx.classes("Component").begin() != &original || &*ctx.fields("Getter").begin() != &score ||
        &*ctx.methods("Update").begin() != &original.methods.front() ||
        &*ctx.functions("Update").begin() != &snapshot.functions.back() ||
        snapshot.functions.back().annotation("Update").get<int>("order", 0) != 0)
        return 2;

    auto getters = score.annotations("Getter");
    if (countRefs<cova::Annotation>(getters) != 2 || score.has("Ignore") || score.find("Ignore") ||
        !score.has("Getter") || score.find("Getter") != &score.annotation("Getter") ||
        score.find("Getter") != &*getters.begin())
        return 3;
    auto it = getters.begin();
    if ((*it).get<std::string>(0) != "getScore" || (*++it).get<std::string>(0) != "readScore")
        return 4;
    const cova::Annotation& note = score.annotation("Note");
    if (!note.has("level") || !note.has(0) || note.has(1) || note.has("missing")) return 9;
    const auto& all = score.annotations();
    if (all.size() != 3 || all[0].name != "Getter" || all[1].name != "Note" || all[2].name != "Getter" ||
        all[1].get<int>(0) != 7 || all[1].get<int>("level") != 4 || all[1].get<int>(1, 8) != 8)
        return 8;
    try {
        score.annotation("Ignore");
        return 5;
    } catch (const std::runtime_error&) {
        // A missing mandatory annotation must be reported.
    }

    GenerateUpdate{}.process(ctx);
    cova::detail::invokeProcessor<GenerateCount>(ctx);
    const auto& result = ctx.patches();
    if (result.size() != 2 || result[0].target != "game/BatchUpdate" ||
        result[0].code.find("c0.tick(trace)") == std::string::npos ||
        result[1].target != "game/Count" || result[1].code.find("return 1;") == std::string::npos)
        return 6;
    cova::detail::invokeProcessor<GetterProcessor>(ctx);
    if (result.size() != 4 || result[2].target != "Example" || result[3].target != "Example" ||
        result[2].code.find("int getScore() const") == std::string::npos ||
        result[3].code.find("int readScore() const") == std::string::npos ||
        result[3].code.find("return this->score;") == std::string::npos)
        return 7;
    return 0;
}

#pragma once

#if defined(_MSVC_LANG)
#  define COVA_SDK_LANG _MSVC_LANG
#else
#  define COVA_SDK_LANG __cplusplus
#endif
#if COVA_SDK_LANG < 201103L
#  error "Cova SDK requires C++11 or later"
#endif

#include <cstddef>
#include <iostream>
#include <map>
#include <memory>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <unordered_map>
#include <utility>
#include <vector>

#include "detail/dictionary.hpp"
#include "detail/ranges.hpp"

namespace cova {
class Context;
struct Processor {
    virtual ~Processor() = default;
    virtual void process(Context& ctx) = 0;
};

namespace detail {
// Immutable type-erased values. An inline function template has one local
// static per type across translation units, including legacy .cpp processors.
class ArgumentValue {
    template<class T> static const void* key() noexcept {
        static char id;
        return &id;
    }
    const void* type_;
    std::shared_ptr<const void> value_;
public:
    template<class T, class U = typename std::decay<T>::type,
             typename std::enable_if<!std::is_same<U, ArgumentValue>::value, int>::type = 0>
    ArgumentValue(T&& value) : type_(key<U>()), value_(std::make_shared<U>(std::forward<T>(value))) {
        static_assert(std::is_copy_constructible<U>::value, "annotation arguments must be copy constructible");
    }
    template<class T> const T* get() const noexcept {
        return type_ == key<typename std::remove_cv<T>::type>() ? static_cast<const T*>(value_.get()) : nullptr;
    }
};
} // namespace detail

// One occurrence of a dictionary annotation. Its name is independent of C++
// types. Values keep their host types, with string literals owned as strings.
struct Annotation final {
    std::string name;
    std::map<std::string, detail::ArgumentValue> named;
    std::vector<detail::ArgumentValue> positional;

    explicit Annotation(std::string n = {}) : name(std::move(n)) {}

    bool has(const std::string& key) const { return lookup(key) != nullptr; }
    bool has(std::size_t index) const { return lookup(index) != nullptr; }

    template<class T> Annotation& set(const std::string& key, T&& value) {
        if (!named.emplace(key, store(std::forward<T>(value))).second)
            throw std::runtime_error("duplicate argument @" + name + "." + key);
        return *this;
    }
    template<class T> Annotation& add(T&& value) {
        positional.push_back(store(std::forward<T>(value)));
        return *this;
    }

    // Use the fallback only for absent arguments. A mismatched type is an error.
    template<class T, class Key> const T& get(const Key& key) const {
        if (const auto* v = read<T>(key)) return *v;
        throw std::runtime_error("missing argument @" + name + label(key));
    }
    template<class T, class Key> T get(const Key& key, T fallback) const {
        if (const auto* v = read<T>(key)) return *v;
        return fallback;
    }

private:
    template<class T> static detail::ArgumentValue store(T&& value) {
        return std::forward<T>(value);
    }
    static detail::ArgumentValue store(const char* text) {
        if (!text) throw std::runtime_error("null annotation string");
        return std::string(text);
    }
    static detail::ArgumentValue store(char* text) { return store(static_cast<const char*>(text)); }

    static std::string label(const std::string& key) { return "." + key; }
    static std::string label(std::size_t index) { return "[" + std::to_string(index) + "]"; }
    const detail::ArgumentValue* lookup(const std::string& key) const {
        auto it = named.find(key);
        return it == named.end() ? nullptr : &it->second;
    }
    const detail::ArgumentValue* lookup(std::size_t index) const {
        return index < positional.size() ? &positional[index] : nullptr;
    }
    template<class T, class Key> const T* read(const Key& key) const {
        const detail::ArgumentValue* value = lookup(key);
        if (!value) return nullptr;
        if (const auto* v = value->get<T>()) return v;
        throw std::runtime_error("type mismatch for @" + name + label(key));
    }
};

using annotation = Annotation;

// A position is meaningful only within the current processor snapshot.
class CppPosition {
    friend struct Annotated;
    friend class Context;
    std::size_t id_;
    char placement_;
    CppPosition(std::size_t id, char placement) : id_(id), placement_(placement) {}
};

// Source text is stored once per parsed file (including generated fragments).
// Nodes refer to the stable source manager with non-owning pointers.
struct SourceSpan {
    std::size_t fileId = 0;
    std::size_t begin = 0;
    std::size_t end = 0;
    SourceSpan() = default;
    SourceSpan(std::size_t f, std::size_t b, std::size_t e) : fileId(f), begin(b), end(e) {}
};

struct SourceView {
    const char* data = nullptr;
    std::size_t size = 0;
    std::string str() const { return size ? std::string(data, size) : std::string(); }
    operator std::string() const { return str(); }
};

class SourceManager {
    std::vector<std::string> buffers_;
public:
    std::size_t add(std::string code) {
        buffers_.push_back(std::move(code));
        return buffers_.size() - 1;
    }
    SourceView view(SourceSpan span) const {
        if (span.fileId >= buffers_.size())
            throw std::out_of_range("invalid Cova source file ID");
        const std::string& buffer = buffers_[span.fileId];
        if (span.begin > span.end || span.end > buffer.size())
            throw std::out_of_range("invalid Cova source span");
        SourceView result;
        result.data = buffer.data() + span.begin;
        result.size = span.end - span.begin;
        return result;
    }
};

// Preserve every occurrence, including repeated names, in source order.
// Processors query these objects by const reference from the shared snapshot.
struct Annotated {
private:
    std::vector<Annotation> annotations_;
    struct NameIs {
        std::string name;
        bool operator()(const Annotation& data) const { return data.name == name; }
    };

public:
    std::size_t sourceId = 0;
    SourceSpan sourceSpan;
    const SourceManager* sourceManager = nullptr;

    SourceView spelling() const {
        if (!sourceManager) throw std::logic_error("Cova source manager not bound");
        return sourceManager->view(sourceSpan);
    }

    CppPosition before() const { return {sourceId, 'B'}; }
    CppPosition after() const { return {sourceId, 'A'}; }

protected:
    CppPosition bodyStart() const { return {sourceId, 'S'}; }
    CppPosition bodyEnd() const { return {sourceId, 'E'}; }

public:
    Annotation& addAnnotation(std::string name) {
        annotations_.emplace_back(std::move(name));
        return annotations_.back();
    }
    const Annotation* find(const std::string& name) const {
        for (const auto& data : annotations_)
            if (data.name == name) return &data;
        return nullptr;
    }
    bool has(const std::string& name) const { return find(name) != nullptr; }
    const Annotation& annotation(const std::string& name) const {
        if (const auto* data = find(name)) return *data;
        throw std::runtime_error("missing annotation @" + name);
    }
    const std::vector<Annotation>& annotations() const { return annotations_; }
    detail::Selection<const std::vector<Annotation>&, NameIs> annotations(std::string name) const {
        return {annotations_, NameIs{std::move(name)}};
    }
};

enum class ClassKind { Class, Struct, Alias };

template<bool StructTag> struct Record;
using Class = Record<false>;
using Struct = Record<true>;

struct PointerQualifier {
    bool isConst = false;
    bool isVolatile = false;

    PointerQualifier() = default;
    PointerQualifier(bool c, bool v) : isConst(c), isVolatile(v) {}
};

// spelling preserves the type expression at the use site. Only resolved
// Cova records have a qualified name and a declaration in this snapshot.
struct TypeRef {
    std::string spelling, name, qualified;
    const Class* declaration = nullptr;

    // Written qualifiers on the object and on each '*' (inner to outer).
    // Example: in "const T* volatile&", isConst and pointers[0].isVolatile
    // are true, as is isLValueReference. The reference adds no pointer level.
    bool isConst = false;
    bool isVolatile = false;
    std::vector<PointerQualifier> pointers;
    std::size_t pointerDepth = 0; // Synchronized when the snapshot is linked.
    bool isLValueReference = false;
    bool isRValueReference = false;
    // Extents in declaration order, without brackets. An omitted bound is "".
    std::vector<std::string> arrayDimensions;
    bool isArray = false; // Synchronized by linkTypes(), like pointerDepth.
    bool isPartial = false; // Some type details are available only in spelling.

    bool isPointer() const noexcept { return !pointers.empty(); }
    bool isReference() const noexcept { return isLValueReference || isRValueReference; }

    TypeRef() = default;
    TypeRef(std::string source, std::string shortName, std::string target)
        : spelling(std::move(source)), name(std::move(shortName)), qualified(std::move(target)) {}
};

struct Base : TypeRef {
    std::string access;
    bool isVirtual = false;

    Base() = default;
    Base(std::string source, std::string shortName, std::string target, std::string visibility, bool virt)
        : TypeRef(std::move(source), std::move(shortName), std::move(target)),
          access(std::move(visibility)), isVirtual(virt) {}
};

struct Field : Annotated {
    std::string owner, name, initializer, access, origin;
    TypeRef type;
    bool isStatic = false;
    bool isMutable = false;
    bool isConstexpr = false;
    bool isInline = false;
    bool isThreadLocal = false;
    std::string bitWidth; // Width expression of a bit-field, without the colon.
};

struct Parameter {
    std::string name;
    TypeRef type;
    std::string defaultValue;
};

namespace detail {
struct Callable : Annotated {
    using Annotated::bodyStart;
    using Annotated::bodyEnd;
    std::string owner, name, initializer, access, origin, signature;
    TypeRef returnType; // Empty for constructors and destructors.
    std::vector<Parameter> parameters;
    // Written specifiers only. A conditional noexcept is recorded even
    // when the expression is false. The SDK does not evaluate it.
    bool isInline = false;
    bool isConstexpr = false;
    bool isConsteval = false;
    bool isNoexcept = false;
    std::string noexceptExpression;
    bool isDeleted = false;
    bool isDefaulted = false;
};
} // namespace detail

struct Method : detail::Callable {
    bool isStatic = false;
    bool isVirtual = false;
    bool isConst = false;
    bool isOverride = false;
    bool isFinal = false;
    bool isConstructor = false;
    bool isDestructor = false;
    bool isExplicit = false;
    std::string explicitExpression; // Condition as written, empty for bare explicit.
    bool isVolatile = false;
    bool isPureVirtual = false;
    bool isLValueQualified = false;
    bool isRValueQualified = false;
};

struct Function : detail::Callable {
    std::string qualified;
};

template<bool StructTag> struct Record : Annotated {
    using Annotated::bodyStart;
    using Annotated::bodyEnd;
    std::string name, qualified, origin;
    std::vector<Field> fields;
    std::vector<Method> methods;
    bool isStruct = StructTag;
    ClassKind kind = StructTag ? ClassKind::Struct : ClassKind::Class;
    std::vector<Base> bases;
};

// All project types, including aliases, use Class in the snapshot.
// kind distinguishes records from aliases. An alias has no independent
// fields, methods or bases even if its target is another Cova class. Struct remains available to SDK clients.
struct Snapshot {
    std::shared_ptr<SourceManager> sources = std::make_shared<SourceManager>();
    std::vector<Class> types;
    std::vector<Function> functions;

    // Finish all vector growth before linking. Native builders that change
    // the records or type references must relink before creating Context.
    void linkTypes() {
        // Rebind after copying/moving the snapshot. All nodes share one
        // manager, while SourceSpan remains a small value object.
        for (auto& cls : types) {
            cls.sourceManager = sources.get();
            for (auto& field : cls.fields) field.sourceManager = sources.get();
            for (auto& method : cls.methods) method.sourceManager = sources.get();
        }
        for (auto& fn : functions) fn.sourceManager = sources.get();
        index_.clear();
        index_.reserve(2 * types.size());
        for (std::size_t i = 0; i < types.size(); ++i) {
            const auto& name = types[i].qualified;
            if (!name.empty() && !index_.emplace(name, i).second)
                throw std::runtime_error("duplicate class " + name);
            if (!name.empty()) index_.emplace("::" + name, i);
        }
        for (auto& cls : types) {
            for (auto& base : cls.bases) link(base);
            for (auto& field : cls.fields) link(field.type);
            for (auto& method : cls.methods) linkCallable(method);
        }
        for (auto& fn : functions) linkCallable(fn);
    }
    void linkBases() { linkTypes(); } // Existing native builders.

    const Class* findClass(const std::string& name) const {
        if (name.empty()) return nullptr;
        const auto it = index_.find(name);
        return it == index_.end() ? nullptr : &types.at(it->second);
    }

    Snapshot() = default;
    Snapshot(std::vector<Class> records, std::vector<Function> globals = {})
        : types(std::move(records)), functions(std::move(globals)) { linkTypes(); }
    // Copies must point into the new snapshot. Moving a vector with its
    // default allocator transfers ownership of the original storage.
    Snapshot(const Snapshot& rhs) : sources(rhs.sources), types(rhs.types), functions(rhs.functions) { linkTypes(); }
    Snapshot& operator=(const Snapshot& rhs) {
        if (this != &rhs) *this = Snapshot(rhs);
        return *this;
    }
    Snapshot(Snapshot&& rhs) noexcept
        : sources(std::move(rhs.sources)), types(std::move(rhs.types)),
          functions(std::move(rhs.functions)) { linkTypes(); }
    Snapshot& operator=(Snapshot&& rhs) noexcept {
        if (this != &rhs) {
            sources = std::move(rhs.sources);
            types = std::move(rhs.types);
            functions = std::move(rhs.functions);
            linkTypes();
        }
        return *this;
    }

private:
    void link(TypeRef& ref) const {
        ref.pointerDepth = ref.pointers.size();
        ref.isArray = !ref.arrayDimensions.empty();
        ref.declaration = findClass(ref.qualified);
        if (!ref.qualified.empty() && !ref.declaration)
            throw std::runtime_error("missing type declaration " + ref.qualified);
    }
    void linkCallable(detail::Callable& fn) const {
        link(fn.returnType);
        for (auto& param : fn.parameters) link(param.type);
    }
    std::unordered_map<std::string, std::size_t> index_;
};

struct Emission {
    char kind; // I: raw C++ insertion, M: member, D: declaration beside a type, U: new unit
    std::string target, code;
};

class Context {
    std::string origin_;
    const Snapshot& snapshot_;
    std::vector<Emission> patches_;

    struct HasAnnotation {
        std::string name;
        bool operator()(const Annotated& node) const { return node.has(name); }
    };
    template<class Range> using Matching = detail::Selection<Range, HasAnnotation>;
    using Fields = detail::Members<Class, Field>;
    using Methods = detail::Members<Class, Method>;

public:
    Context(std::string origin, const Snapshot& project)
        : origin_(std::move(origin)), snapshot_(project) {}
    Context(std::string, Snapshot&&) = delete;
    // Preserve the previous pointer form for native callers with a snapshot.
    Context(std::string origin, const Snapshot* project)
        : Context(std::move(origin), project ? *project : throw std::invalid_argument("missing snapshot")) {}

    const Class* findClass(const std::string& qualified) const { return snapshot_.findClass(qualified); }
    const std::vector<Class>& classes() const { return snapshot_.types; }
    const std::vector<Function>& functions() const { return snapshot_.functions; }
    // Flatten lazily. Queries never copy a class, member or annotation.
    Fields fields() const { return detail::flatten(classes(), &Class::fields); }
    Methods methods() const { return detail::flatten(classes(), &Class::methods); }
    Matching<const std::vector<Class>&> classes(std::string name) const {
        return {classes(), HasAnnotation{std::move(name)}};
    }
    Matching<Fields> fields(std::string name) const {
        return {fields(), HasAnnotation{std::move(name)}};
    }
    Matching<Methods> methods(std::string name) const {
        return {methods(), HasAnnotation{std::move(name)}};
    }
    Matching<const std::vector<Function>&> functions(std::string name) const {
        return {functions(), HasAnnotation{std::move(name)}};
    }

    // Raw snippets are emitted after dependency analysis. Use addMember for
    // ordinary Cova declarations that need parsing or out-of-line definitions.
    void insertCpp(CppPosition position, std::string code) {
        if (!position.id_) error("insertCpp requires a declaration from the project snapshot");
        if (code.find('\0') != std::string::npos) error("insertCpp cannot emit a null byte");
        if (code.empty()) return;
        patches_.push_back({'I', position.placement_ + std::to_string(position.id_), std::move(code)});
    }
    void addMember(std::string owner, std::string code) {
        if (owner.empty()) error("addMember requires a qualified class or struct name");
        patches_.push_back({'M', std::move(owner), std::move(code)});
    }
    // Processors have no implicit current file. Use a project record or type
    // alias as the anchor for a declaration in its source unit and namespace.
    void addDeclaration(std::string owner, std::string code) {
        if (owner.empty()) error("addDeclaration requires a qualified class or struct name");
        patches_.push_back({'D', std::move(owner), std::move(code)});
    }
    void addUnit(std::string path, std::string code) {
        patches_.push_back({'U', std::move(path), std::move(code)});
    }

    [[noreturn]] void error(const std::string& message) const { throw std::runtime_error(message); }
    void warning(const std::string& message) const {
        std::cerr << origin_ << ": warning: " << message << '\n';
    }
    const std::vector<Emission>& patches() const noexcept { return patches_; }
};

namespace detail {
// Discover concrete processors without constructing them or their helpers.
template<class T>
struct ProcessorTraits {
    static constexpr bool processor = std::is_base_of<Processor, T>::value;
    static constexpr bool concrete = processor && !std::is_abstract<T>::value;
    static_assert(!processor || std::is_convertible<T*, Processor*>::value,
                  "expected a public, unambiguous cova::Processor base");
    static_assert(!concrete || std::is_default_constructible<T>::value,
                  "a concrete processor must be default constructible");
};

template<class T>
constexpr bool registerType() { return ProcessorTraits<T>::concrete; }

template<class T>
void invokeProcessor(Context& ctx) {
    static_assert(registerType<T>(), "expected a concrete processor");
    T instance{};
    static_cast<Processor&>(instance).process(ctx);
}

// Legacy free functions use the same processor dispatch as named types.
template<void (*Entry)(Context&)>
struct FunctionProcessor final : Processor {
    void process(Context& ctx) override { Entry(ctx); }
};
} // namespace detail
} // namespace cova

#undef COVA_SDK_LANG

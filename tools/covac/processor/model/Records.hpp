#pragma once

#if defined(_MSVC_LANG)
#  define COVA_SDK_LANG _MSVC_LANG
#else
#  define COVA_SDK_LANG __cplusplus
#endif
#if COVA_SDK_LANG < 201103L
#  error "Cova SDK requires C++11 or later"
#endif

#include "TypeData.hpp"
#include <cstddef>
#include <algorithm>
#include <set>
#include <iostream>
#include <map>
#include <memory>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <typeinfo>
#include <unordered_map>
#include <utility>
#include <vector>

#include "../detail/dictionary.hpp"
#include "../detail/cst.hpp"
#include "../detail/ranges.hpp"

namespace cova {
class Context;
struct ProcessorBase {
    virtual ~ProcessorBase() = default;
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
struct Expression { std::string spelling; };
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

// spelling preserves the type expression at the use site. Only resolved
// Cova records have a qualified name and a declaration in this snapshot.
struct TypeRef : TypeData {
    using TypeData::TypeData;
    TypeRef() = default;
    const Class* declaration = nullptr;
    std::size_t pointerDepth = 0;
    bool isArray = false;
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
    // Keep every branch in classes(), with the compiler's first definition for lookup.
    bool conditionalAlternative = false;
    ClassKind kind = StructTag ? ClassKind::Struct : ClassKind::Class;
    std::vector<Base> bases;
};

// All project types, including aliases, use Class in the snapshot.
// kind distinguishes records from aliases. An alias has no independent
// fields, methods or bases even if its target is another Cova class. Struct remains available to SDK clients.
} // namespace cova

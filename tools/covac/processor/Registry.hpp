#pragma once
#include "Context.hpp"

namespace cova {
namespace detail {
// Discover concrete processors without constructing them or their helpers.
template<class T>
struct ProcessorTraits {
    static constexpr bool processor = std::is_base_of<ProcessorBase, T>::value;
    static constexpr bool concrete = processor && !std::is_abstract<T>::value;
    static_assert(!processor || std::is_convertible<T*, ProcessorBase*>::value,
                  "expected a public, unambiguous cova::ProcessorBase base");
    static_assert(!concrete || std::is_default_constructible<T>::value,
                  "a concrete processor must be default constructible");
};

template<class T>
constexpr bool registerType() { return ProcessorTraits<T>::concrete; }

template<class T>
void invokeProcessor(Context& ctx) {
    static_assert(registerType<T>(), "expected a concrete processor");
    T instance{};
    static_cast<ProcessorBase&>(instance).process(ctx);
}

// Snapshot policy is metadata, never a second invocation of process().
enum class AnnotationRole { Attribute, Syntax, Implementation, Alternatives, Standalone };
using RoleLookup = AnnotationRole (*)(const std::string&);
struct ProcessorEntry {
    std::size_t source;
    std::string name;
    void (*invoke)(Context&);
    RoleLookup role;
};
inline std::vector<ProcessorEntry>& entries() {
    static std::vector<ProcessorEntry> list;
    return list;
}

struct Registration {
    static AnnotationRole attribute(const std::string&) { return AnnotationRole::Attribute; }
    Registration(std::size_t source, const char* name, void (*invoke)(Context&), RoleLookup role = &attribute) {
        entries().push_back({source, name, invoke, role});
    }
};

// Registration belongs to the translation unit that defines the processor.
// A private slot also keeps duplicate definitions in different files visible
// to the registry instead of letting the linker merge them silently.
namespace {
#ifndef COVA_SOURCE_INDEX
constexpr std::size_t registrationSource = 0;
#else
constexpr std::size_t registrationSource = COVA_SOURCE_INDEX;
#endif

template<class T>
struct AutoRegistration : Registration {
    AutoRegistration() : Registration(registrationSource, typeid(T).name(), &invokeProcessor<T>, &T::covaAnnotationRole) {}
    static AutoRegistration instance;
};
template<class T>
AutoRegistration<T> AutoRegistration<T>::instance;
} // namespace

// Keep input-file order independent of linker initialization order.
inline std::vector<ProcessorEntry> processorList() {
    auto list = entries();
    std::stable_sort(list.begin(), list.end(), [](const ProcessorEntry& a, const ProcessorEntry& b) {
        return a.source < b.source;
    });
    std::set<std::string> names;
    for (const auto& entry : list)
        if (!names.insert(entry.name).second)
            throw std::runtime_error("duplicate host type " + entry.name);
    return list;
}
} // namespace detail

template<class T>
struct Processor : ProcessorBase {
    static detail::AnnotationRole covaAnnotationRole(const std::string&) {
        return detail::AnnotationRole::Attribute;
    }
private:
    // Force registration even when no user code constructs T. The callback
    // instantiates T only when the runner dispatches it.
    static constexpr auto registration = &detail::AutoRegistration<T>::instance;
    static_assert(registration != nullptr, "processor registration must be instantiated");
};
} // namespace cova

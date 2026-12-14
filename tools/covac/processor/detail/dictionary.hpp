#pragma once
#include <utility>

namespace cova {
namespace detail {

// Name only the keys. The host C++ compiler still parses and type-checks the
// values, including commas in template arguments, calls and lambda bodies.
template<class T> struct NamedValue {
    const char* key;
    T value;
};

struct ArgumentKey {
    const char* key;
    template<class T> NamedValue<T&&> operator=(T&& value) const {
        return {key, std::forward<T>(value)};
    }
};

// Used as one braced initializer per annotation. Evaluate expressions in
// source order and store their values before the full expression ends.
struct Arguments {
    template<class Data, class T> static void append(Data& data, T&& value) {
        data.add(std::forward<T>(value));
    }
    template<class Data, class T> static void append(Data& data, NamedValue<T>&& value) {
        data.set(value.key, std::forward<T>(value.value));
    }
    template<class Data, class... Values> Arguments(Data& data, Values&&... values) {
        const int done[] = {0, (append(data, std::forward<Values>(values)), 0)...};
        (void)done;
    }
};

} // namespace detail
} // namespace cova

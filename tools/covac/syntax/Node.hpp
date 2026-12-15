#pragma once
#include "Schema.hpp"

namespace covac::syntax {
using namespace cst;
// Borrowed CST view. All offsets refer to the original UTF-8 buffer.
struct Syntax {
    Node n{};
    explicit operator bool() const { return !ts_node_is_null(n); }
    Form kind() const { return *this ? form(n) : Form::Other; }
    Form token() const { return *this && ts_node_child_count(n) ? form(ts_node_child(n, 0)) : kind(); }
    size_t begin() const { return *this ? ts_node_start_byte(n) : string::npos; }
    size_t end() const { return *this ? ts_node_end_byte(n) : string::npos; }
    Syntax get(View key) const { return *this ? Syntax{field(n, key)} : Syntax{}; }
    Syntax child(uint32_t i = 0) const { return *this ? Syntax{ts_node_named_child(n, i)} : Syntax{}; }
    Syntax next() const { return *this ? Syntax{ts_node_next_sibling(n)} : Syntax{}; }
    template <class F> void each(F f, bool all = false) const {
        if (!*this)
            return;
        auto count = ts_node_child_count(n);
        for (uint32_t i = 0; i < count; ++i) {
            Syntax x{ts_node_child(n, i)};
            if (!ts_node_is_extra(x.n) && (all || ts_node_is_named(x.n)))
                f(x);
        }
    }
    Syntax find(Form k) const {
        Syntax match;
        each(
            [&](Syntax x) {
                if (!match && x.kind() == k)
                    match = x;
            },
            true);
        return match;
    }
};
inline string clean(View s) {
    const auto a = s.find_first_not_of(" \t\r\n");
    return a == View::npos ? "" : string(s.substr(a, s.find_last_not_of(" \t\r\n") - a + 1));
}
inline Syntax inner(Syntax x) {
    auto d = x.get("declarator");
    if (d)
        return d;
    if (x.kind() == Form::Ref || x.kind() == Form::Group)
        return x.child();
    return {};
}
struct Shape {
    Syntax id, fn;
    vector<Syntax> chain;
    bool grouped = false;
    explicit Shape(Syntax d) {
        for (; d; d = inner(d)) {
            chain.push_back(d);
            if (d.kind() == Form::Function)
                fn = d;
            if (d.kind() == Form::Group)
                grouped = true;
            id = d;
        }
    }
};
} // namespace covac::syntax

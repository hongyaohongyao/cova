#pragma once

#include <cstddef>
#include <iterator>
#include <memory>
#include <utility>
#include <vector>

namespace cova {
namespace detail {

// The snapshot owns the data. Query iterators expose references to it.
template<class T> struct QueryTraits {
    using iterator_category = std::forward_iterator_tag;
    using difference_type = std::ptrdiff_t;
    using value_type = T;
    using reference = const T&;
    using pointer = const T*;
};

template<class Parent, class Child> struct Members {
    const std::vector<Parent>& parents;
    std::vector<Child> Parent::* member;

    struct iterator : QueryTraits<Child> {
        const std::vector<Parent>* parents = nullptr;
        std::vector<Child> Parent::* member = nullptr;
        std::size_t outer = 0, inner = 0;

        iterator() = default;
        iterator(const Members& view, std::size_t i)
            : parents(&view.parents), member(view.member), outer(i) { skip_empty(); }
        const std::vector<Child>& group() const { return (*parents)[outer].*member; }
        void skip_empty() {
            while (outer != parents->size() && inner == group().size()) {
                ++outer;
                inner = 0;
            }
        }
        const Child& operator*() const { return group()[inner]; }
        const Child* operator->() const { return std::addressof(**this); }
        iterator& operator++() {
            ++inner;
            skip_empty();
            return *this;
        }
        iterator operator++(int) { auto old = *this; ++*this; return old; }
        bool operator==(const iterator& rhs) const {
            return parents == rhs.parents && member == rhs.member && outer == rhs.outer && inner == rhs.inner;
        }
        bool operator!=(const iterator& rhs) const { return !(*this == rhs); }
    };
    iterator begin() const { return {*this, 0}; }
    iterator end() const { return {*this, parents.size()}; }
};

template<class Parent, class Child>
Members<Parent, Child> flatten(const std::vector<Parent>& parents, std::vector<Child> Parent::* member) {
    return {parents, member};
}

template<class Parent, class Child>
void flatten(const std::vector<Parent>&&, std::vector<Child> Parent::*) = delete;

// Borrow snapshot vectors by reference and store nested Members views by
// value so they outlive the temporary returned by fields() or methods().
template<class Range, class Predicate> struct Selection {
    Range source;
    Predicate predicate;
    using Position = decltype(std::begin(std::declval<const Range&>()));
    using Item = typename std::iterator_traits<Position>::value_type;

    struct iterator : QueryTraits<Item> {
        const Selection* view = nullptr;
        Position current{};

        iterator() = default;
        iterator(const Selection* v, Position pos) : view(v), current(pos) {}
        void seek() {
            const auto last = std::end(view->source);
            while (current != last && !view->predicate(*current)) ++current;
        }
        const Item& operator*() const { return *current; }
        const Item* operator->() const { return std::addressof(*current); }
        iterator& operator++() {
            ++current;
            seek();
            return *this;
        }
        iterator operator++(int) { auto old = *this; ++*this; return old; }
        bool operator==(const iterator& rhs) const { return current == rhs.current; }
        bool operator!=(const iterator& rhs) const { return !(*this == rhs); }
    };
    iterator begin() const {
        iterator first(this, std::begin(source));
        first.seek();
        return first;
    }
    iterator end() const { return {this, std::end(source)}; }
};

} // namespace detail
} // namespace cova

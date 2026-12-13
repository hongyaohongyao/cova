#include <math/Numbers.hpp>
#include <iostream>

int main() {
    math::Counter counter;
    counter.increment(math::add(3, 4));
    counter.increment();
    std::cout << counter.value << '\n';
    return counter.value == 8 ? 0 : 1;
}

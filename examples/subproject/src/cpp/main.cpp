#include <math/Numbers.hpp>
#include <iostream>

int main() {
    math::Counter counter;
    counter.add(7);
    std::cout << "subproject Cova: " << counter.getValue() << '\n';
    return counter.getValue() == 7 ? 0 : 1;
}

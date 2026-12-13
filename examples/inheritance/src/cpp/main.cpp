#include <game/Player.hpp>
#include <iostream>

int main() {
    const int count = game::Player::basePropertyCount();
    std::cout << count << '\n';
    return count == 2 ? 0 : 1;
}

#include <game/Player.hpp>
#include <iostream>

int main() {
    const game::Player player{};
    geometry::Point delta;
    delta.x = 3;
    delta.y = 4;
    const auto one = player.shifted(delta);
    const auto two = player.shifted(delta, 2);
    game::Player other;
    other.setPosition(geometry::Point(delta));
    const auto moved = other.shifted(delta);
    const int xy[2] = {3, 4};
    static_assert(noexcept(other.matches(xy)), "the wrapper must preserve noexcept");
    bool (game::Player::*matches)(const int*) const & = &game::Player::matches;
    std::cout << one.x << ',' << one.y << " | " << two.x << ',' << two.y << '\n';
    return one.x == 3 && one.y == 4 && two.x == 6 && two.y == 8 &&
           moved.x == two.x && moved.y == two.y &&
           (other.*matches)(xy) && !(player.*matches)(xy) ? 0 : 1;
}

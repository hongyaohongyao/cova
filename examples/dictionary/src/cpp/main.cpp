#include <Player.hpp>
#include <iostream>

int main() {
    Player player;
    player.runUpdates();
    std::cout << player.value() << '\n';
    return player.value() == 6 ? 0 : 1;
}

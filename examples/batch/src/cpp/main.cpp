#include <game/BatchUpdate.hpp>
#include <game/Count.hpp>
#include <game/Enemy.hpp>
#include <game/Player.hpp>
#include <iostream>
#include <string>

int main() {
    game::Enemy enemy;
    game::Player player;
    std::string trace;
    game::batchUpdate(trace, enemy, player);
    const int count = game::updateCount();
    std::cout << trace << " | player=" << player.ticks << " enemy=" << enemy.ticks
              << " | count=" << count << '\n';
    const bool ok = trace == "sample -> think -> integrate" && player.ticks == 3
                    && enemy.ticks == 1 && count == 3;
    return ok ? 0 : 1;
}

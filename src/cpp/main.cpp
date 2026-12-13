#include <game/Combat.hpp>
#include <game/Enemy.hpp>
#include <game/Player.hpp>
#include <iostream>

int main() {
    game::Player player;
    game::Enemy enemy;
    player.setRival(enemy);
    enemy.setRival(player);

    player.bump();
    enemy.bump();

    int total = game::totalHealth(player, enemy);
    std::cout << "Player HP: " << player.getHealth()
              << " | Enemy HP: " << enemy.health
              << " | Total: " << total << '\n';

    return player.getHealth() == 93 && enemy.health == 38 && total == 131 ? 0 : 1;
}

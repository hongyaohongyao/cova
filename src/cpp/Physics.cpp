#include <Physics.hpp>
#include <game/Player.hpp>

namespace game {

bool Physics::canMove(const Player& player) {
    return player.getHealth() > 0;
}

}

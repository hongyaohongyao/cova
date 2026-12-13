#pragma once
#include <game/Player.fwd.hpp>

namespace game {

struct Physics {
    static bool canMove(const Player& player);
};

}

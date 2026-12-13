#include <game/Aliases.hpp>
#include <game/AliasReport.hpp>
int main() {
    game::Character character{};
    game::Actor actor{};
    game::AttackFn callback = nullptr;
    return character.health != 100 || actor.health != 100 || callback != nullptr ||
           game::aliasReport() != 2;
}

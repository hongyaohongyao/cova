#include <Counter.hpp>
#include <Owner.hpp>
#include <Pet.hpp>
#include <Types.hpp>
#include <Rules.hpp>
#include <View.hpp>
#ifdef STEP
#error STEP leaked from Counter.cpp
#endif

int main() {
    demo::Counter counter;
    if (counter.advance(3) != 2 || counter.advance(3) != 3) return 1;
    demo::Owner owner;
    demo::Pet pet;
    owner.pet = &pet;
    pet.owner = &owner;
    if (pet.owner->score() != 7) return 2;
    static_assert(alignof(demo::Record) == 8);
    demo::Record record;
    if (record.state != demo::Record::State::ready ||
        demo::Pair<int>{record.data.id, 4}.sum() != 7) return 3;
    if (api::limit != 6 || api::adjust(5) != 10 || demo::read(5) != 9) return 4;
    return demo::Inspector{}.read(demo::Vault{}) != 6;
}

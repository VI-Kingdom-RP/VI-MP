#include "ped.h"
#include "../host/natives.h"

namespace vimp::gamehost::ped {

std::int32_t read(EntityRef ref, State state) {
    const Ped p{ref.first, ref.second};
    switch (state) {
    case State::ragdoll: return PED::IS_PED_RAGDOLL(p);
    case State::jumping: return PED::IS_PED_JUMPING(p);
    case State::falling: return PED::IS_PED_FALLING(p);
    case State::climbing: return PED::IS_PED_CLIMBING(p);
    case State::vaulting: return PED::IS_PED_VAULTING(p);
    case State::climbing_ladder: return PED::_IS_PED_CLIMBING_LADDER(p);
    case State::swimming: return PED::IS_PED_SWIMMING(p);
    case State::swimming_underwater: return PED::IS_PED_SWIMMING_UNDER_WATER(p);
    case State::ducking: return PED::IS_PED_DUCKING(p);
    case State::shooting: return PED::IS_PED_SHOOTING(p);
    case State::in_melee: return PED::IS_PED_IN_MELEE_COMBAT(p);
    case State::being_grappled: return PED::GET_PED_IS_BEING_GRAPPLED(p);
    case State::entering_vehicle: return PED::IS_PED_GETTING_INTO_A_VEHICLE(p);
    case State::in_any_vehicle: return PED::IS_PED_IN_ANY_VEHICLE(p, FALSE, FALSE, FALSE);
    }
    return 0; // unknown enum value: do not call the game
}

std::int32_t in_vehicle(EntityRef ped, EntityRef vehicle) {
    return PED::IS_PED_IN_VEHICLE({ped.first, ped.second}, {vehicle.first, vehicle.second}, FALSE, FALSE, FALSE);
}
EntityRef local_ped() {
    const auto p = PLAYER::PLAYER_PED_ID();
    return {p.a, p.b};
}
std::int32_t local_player_index() { return PLAYER::GET_PLAYER_INDEX(); }

// Read in the exe (1.0.2.1): _GET_PED_SWEAT (game+0x4BCD940) returns the float at +0x374 of the ped's wetness data, the
// one SET_PED_SWEAT (game+0x4BDA790) writes.
float sweat(EntityRef ped) { return PED::_0x3EBFABE9D5A7677E(Ped{ped.first, ped.second}); }
void set_sweat(EntityRef ped, float amount) { PED::SET_PED_SWEAT(Ped{ped.first, ped.second}, amount); }

} // namespace vimp::gamehost::ped

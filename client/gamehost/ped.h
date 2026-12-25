#pragma once

#include "natives.h"

namespace vimp::gamehost::ped {

// Script-thread observations, not network state. Read exactly the observation
// requested; do not probe all states, cache across frames, or suppress errors.
// Return the SDK's signed predicate value, including non-canonical true values.
enum class State {
    ragdoll, jumping, falling, climbing, vaulting, climbing_ladder,
    swimming, swimming_underwater, ducking, shooting, in_melee, being_grappled,
    entering_vehicle, in_any_vehicle
};
std::int32_t read(EntityRef ped, State state);
std::int32_t in_vehicle(EntityRef ped, EntityRef vehicle);
EntityRef local_ped();
std::int32_t local_player_index();

// Our own player, as a server script asks (playerorders.h). `place` takes the point as SET_ENTITY_COORDS does.
void place(EntityRef ped, float x, float y, float z);
void turn(EntityRef ped, float heading);
void hold(EntityRef ped, bool still);
void ask_ground(float x, float y, float z);
// The wanted level. `raise_stars` only raises it (its crime is reported like one of the game's own, game+0x2367480);
// `clear_stars` takes effect a moment later.
std::int32_t stars(EntityRef ped);
void raise_stars(EntityRef ped, std::int32_t level);
void clear_stars(EntityRef ped);

} // namespace vimp::gamehost::ped

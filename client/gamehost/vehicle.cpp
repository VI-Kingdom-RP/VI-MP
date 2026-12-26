#include "vehicle.h"
#include <cstring>
#include "../host/natives.h"

namespace vimp::gamehost {

float vehicle_engine_health(EntityRef v) {
    return VEHICLE::GET_VEHICLE_ENGINE_HEALTH(Vehicle{v.first, v.second});
}

float vehicle_body_health(EntityRef v) {
    return VEHICLE::GET_VEHICLE_BODY_HEALTH(Vehicle{v.first, v.second});
}

// GET_VEHICLE_PETROL_TANK_HEALTH (game+0x4A87020) and SET_VEHICLE_PETROL_TANK_HEALTH (game+0x4A94170).
float vehicle_tank_health(EntityRef v) {
    return VEHICLE::GET_VEHICLE_PETROL_TANK_HEALTH(Vehicle{v.first, v.second});
}

void hurt_vehicle(EntityRef v, float engine, float tank) {
    const Vehicle vehicle{v.first, v.second};
    if (engine > 0.f) {
        const float left = vehicle_engine_health(v) - engine;
        VEHICLE::SET_VEHICLE_ENGINE_HEALTH(vehicle, left > 0.f ? left : 0.f);
    }
    if (tank > 0.f) {
        const float left = vehicle_tank_health(v) - tank;
        VEHICLE::SET_VEHICLE_PETROL_TANK_HEALTH(vehicle, left > 0.f ? left : 0.f);
    }
}

void unlock_vehicle_doors(EntityRef v) {
    VEHICLE::SET_VEHICLE_DOORS_LOCKED(Vehicle{v.first, v.second}, 1);
}

// GET_VEHICLE_PETROL_CAPACITY_AND_LEVEL and SET_PETROL_LEVEL_FRACTION: not in the name table.
void vehicle_petrol(EntityRef v, float& capacity, float& level) {
    gta::invoke<void>(0x9D3825FF88C2ACF0ull, Vehicle{v.first, v.second}, &capacity, &level);
}

void set_vehicle_petrol(EntityRef v, float fraction) {
    gta::invoke<void>(0x27AF2B2CB362AC7Bull, Vehicle{v.first, v.second}, fraction);
}

// IS_VEHICLE_SEARCHLIGHT_ON (game+0x4AA6F20) and SET_VEHICLE_SEARCHLIGHT (vehicle, on, two flags kept at +0xE5 and +0xE6
// of the light; game+0x4A9C690): both go by the light's variable 0xC933E605.
bool vehicle_searchlight(EntityRef v) {
    return VEHICLE::_0x75184D8663916D1F(Vehicle{v.first, v.second}) != FALSE;
}

void set_vehicle_searchlight(EntityRef v, bool on) {
    VEHICLE::_0x656F4E4D7BF52DB0(Vehicle{v.first, v.second}, on ? TRUE : FALSE, FALSE, FALSE);
}

// Read in the exe (1.0.2.1). GET_RADIO_STATION_NAME (game+0x4BF4A40) gives the hash of the station at a place of the list,
// one fixed hash past its end. 0x334FA1E99A0A0520 (entity, settings; game+0x4BF73E0) reads the settings after 8 bytes: u32
// who sets it (8: a script), u32 the station, three hashes (a list of stations, a genre, an object; 0: none), i32 1 on or 2
// off, i32 0, two i32 below 0 when not used, six flags (the first, fourth and fifth on as the game's own default), and puts
// them over what the vehicle's radio had. It copies them. 0x4ED9D3B85094E07B (game+0x4BF7E10) takes a script's on or off
// away. When a player tunes the radio the game drops everything put over it (game+0x36A7770).
bool play_vehicle_radio(EntityRef v, int station) {
    constexpr int kPastTheEnd = 254;
    if (station < 0 || station >= kPastTheEnd) return false;
    const int hash = AUDIO::GET_RADIO_STATION_NAME(station);
    if (!hash || hash == AUDIO::GET_RADIO_STATION_NAME(kPastTheEnd)) return false;
    alignas(16) static unsigned char block[64];
    std::memset(block, 0, sizeof block);
    const int settings[9] = {8, hash, 0, 0, 0, 1, 0, -1, -1};
    std::memcpy(block + 8, settings, sizeof settings);
    block[8 + 0x24] = block[8 + 0x27] = block[8 + 0x28] = 1;
    const Vehicle car{v.first, v.second};
    return AUDIO::_0x334FA1E99A0A0520(car, reinterpret_cast<Any>(block)) != FALSE;
}

void release_vehicle_radio(EntityRef v) { _UNNAMED::_0x4ED9D3B85094E07B(Vehicle{v.first, v.second}); }

void set_vehicle_density_this_frame(float normal, float random, float parked) {
    VEHICLE::SET_VEHICLE_DENSITY_MULTIPLIER_THIS_FRAME(normal);
    VEHICLE::SET_RANDOM_VEHICLE_DENSITY_MULTIPLIER_THIS_FRAME(random);
    VEHICLE::SET_PARKED_VEHICLE_DENSITY_MULTIPLIER_THIS_FRAME(parked);
}

} // namespace vimp::gamehost

#include "vehicle.h"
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

void set_vehicle_density_this_frame(float normal, float random, float parked) {
    VEHICLE::SET_VEHICLE_DENSITY_MULTIPLIER_THIS_FRAME(normal);
    VEHICLE::SET_RANDOM_VEHICLE_DENSITY_MULTIPLIER_THIS_FRAME(random);
    VEHICLE::SET_PARKED_VEHICLE_DENSITY_MULTIPLIER_THIS_FRAME(parked);
}

} // namespace vimp::gamehost

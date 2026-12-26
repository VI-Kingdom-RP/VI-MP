#include "vehicle.h"
#include "../host/natives.h"

namespace vimp::gamehost {

float vehicle_engine_health(EntityRef v) {
    return VEHICLE::GET_VEHICLE_ENGINE_HEALTH(Vehicle{v.first, v.second});
}

float vehicle_body_health(EntityRef v) {
    return VEHICLE::GET_VEHICLE_BODY_HEALTH(Vehicle{v.first, v.second});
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

// Read in the exe (1.0.2.1). 0xD336C4798690C1D2 (entity, bone index; game+0x3C0EBB0): that bone's piece of the vehicle is off;
// false for a bone with no piece and for a vehicle with none broken yet. 0x6794003CE830F2E7 (entity, bone index, vanish;
// game+0x3C05E80) takes it off; only the piece's own bone does, and bone 0 means something else (every piece): never
// asked for. The game's scripts call it on vehicles, beside SET_VEHICLE_DOOR_BROKEN.
uint16_t vehicle_parts_off(EntityRef v, const uint32_t* bones, int count) {
    const Vehicle car{v.first, v.second};
    uint16_t off = 0;
    for (int i = 0; i < count && i < 16; ++i) {
        const int at = ENTITY::GET_ENTITY_BONE_INDEX_BY_NAME(car, static_cast<int>(bones[i]));
        if (at > 0 && _UNNAMED::_0xD336C4798690C1D2(car, at)) off = static_cast<uint16_t>(off | 1 << i);
    }
    return off;
}

bool break_vehicle_part(EntityRef v, uint32_t bone, bool vanish) {
    const Vehicle car{v.first, v.second};
    const int at = ENTITY::GET_ENTITY_BONE_INDEX_BY_NAME(car, static_cast<int>(bone));
    if (at <= 0 || _UNNAMED::_0xD336C4798690C1D2(car, at)) return false;
    _UNNAMED::_0x6794003CE830F2E7(car, at, vanish ? TRUE : FALSE);
    return true;
}

// Read in the exe (1.0.2.1). 0x21198AC5880B28AC (vehicle; game+0x4ABD740): none of the bits that breaking a glass sets
// (game+0x1563CE0) is set. ROLL_DOWN_WINDOW and ROLL_UP_WINDOW (vehicle, window; game+0x5AAC780) set and clear the
// window's own byte at +0x4C0, the one that IS_VEHICLE_WINDOW_INTACT (game+0x4EC0400) answers no for.
bool vehicle_glass_whole(EntityRef v) { return _UNNAMED::_0x21198AC5880B28AC(Vehicle{v.first, v.second}) != FALSE; }

void roll_vehicle_window(EntityRef v, int window, bool down) {
    if (down) VEHICLE::ROLL_DOWN_WINDOW(Vehicle{v.first, v.second}, window);
    else VEHICLE::ROLL_UP_WINDOW(Vehicle{v.first, v.second}, window);
}

void set_vehicle_density_this_frame(float normal, float random, float parked) {
    VEHICLE::SET_VEHICLE_DENSITY_MULTIPLIER_THIS_FRAME(normal);
    VEHICLE::SET_RANDOM_VEHICLE_DENSITY_MULTIPLIER_THIS_FRAME(random);
    VEHICLE::SET_PARKED_VEHICLE_DENSITY_MULTIPLIER_THIS_FRAME(parked);
}

} // namespace vimp::gamehost

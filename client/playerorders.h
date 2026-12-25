// What a server script tells our game to do with our own player and our vehicles (playerorder.h), done with the game's functions.
// Included by vimp.cpp inside its namespace; log lines start "order:".
#pragma once
#include "playerorder.h"

namespace playerorders {

struct State {
    std::vector<playerorder::CarHold> cars;
    playerorder::Hold hold;
    playerorder::Stars stars;
    float at[3] = {0, 0, 0};  // where the ground is asked for
    std::map<uint16_t, Vehicle> held;  // the vehicles of `cars`
    Ped ped{};
    bool broken = false;
} g;

// false: the game faulted; nothing more is done this session.
inline bool guarded(void (*what)(vimp::gamehost::EntityRef, const float*), Ped me, const float* v) {
    __try {
        what({me.a, me.b}, v);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
inline void run(void (*what)(vimp::gamehost::EntityRef, const float*), Ped me, const float* v = nullptr) {
    if (g.broken || guarded(what, me, v)) return;
    g.broken = true;
    logf("order: off: a function of the game failed");
}

inline MyVehicle* ours(uint16_t net) {
    for (auto& [l, mv] : g_myVehicles)
        if (net && mv.net == net && entity_view::exists(mv.veh)) return &mv;
    return nullptr;
}
inline float away(Ped me, const float* v) {
    const Vector3 p = entity_view::coords(me, FALSE);
    return std::hypot(p.x - v[0], p.y - v[1], p.z - v[2]);
}

inline void onCar(const playerorder::Order& o, Ped me, uint64_t now) {
    MyVehicle* mv = ours(o.net);
    if (!mv) {
        logf("order: the server moves vehicle %u, which is not ours here", o.net);
        return;
    }
    mv->prevT = 0;  // the jump is no speed of its own
    if (o.what == playerorder::kCarHeading) {
        run([](vimp::gamehost::EntityRef e, const float* v) { vimp::gamehost::ped::turn(e, v[0]); }, mv->veh, o.v);
        return;
    }
    const bool inside = pedread::in_vehicle(me, mv->veh);
    const Vector3 was = entity_view::coords(mv->veh, FALSE);
    const float d = std::hypot(was.x - o.v[0], was.y - o.v[1], was.z - o.v[2]);
    logf("order: the server puts our vehicle %u at %.1f %.1f %.1f, %.0f m away%s", o.net, o.v[0], o.v[1], o.v[2], d, inside ? ", and us in it" : "");
    const float from = inside ? d : away(me, o.v);
    run([](vimp::gamehost::EntityRef e, const float* v) { vimp::gamehost::ped::place(e, v[0], v[1], v[2]); }, mv->veh, o.v);
    if (from <= playerorder::kFar) return;
    const float on = 1;
    run([](vimp::gamehost::EntityRef e, const float* v) { vimp::gamehost::ped::hold(e, v[0] != 0); }, mv->veh, &on);
    g.cars.erase(std::remove_if(g.cars.begin(), g.cars.end(), [&](const auto& c) { return c.net == o.net; }), g.cars.end());
    playerorder::CarHold c;
    c.net = o.net, c.until = now + playerorder::kGroundMs;
    std::copy(o.v, o.v + 3, c.at);
    g.cars.push_back(c);
    g.held[o.net] = mv->veh;
}

// The vehicles held: let go when the ground is there, and when they are no longer ours. `all`: every one, now.
inline void stepCars(Ped me, uint64_t now, bool all = false) {
    const auto over = [&](const playerorder::CarHold& c) {
        const float d = away(me, c.at);
        if (!all && !c.over(ours(c.net) != nullptr, d, now)) {
            if (now < c.until && d <= playerorder::kFar)
                run([](vimp::gamehost::EntityRef, const float* v) { vimp::gamehost::ped::ask_ground(v[0], v[1], v[2]); }, me, c.at);
            return false;
        }
        const Vehicle v = g.held[c.net];
        g.held.erase(c.net);
        if (entity_view::exists(v)) run([](vimp::gamehost::EntityRef e, const float*) { vimp::gamehost::ped::hold(e, false); }, v);
        return true;
    };
    g.cars.erase(std::remove_if(g.cars.begin(), g.cars.end(), over), g.cars.end());
}

inline void onEvent(const std::string& args) {
    const auto o = playerorder::decode(args);
    const Ped me = pedread::local_ped();
    if (!o || g.broken || !me.valid()) return;
    const uint64_t now = GetTickCount64();
    namespace gh = vimp::gamehost::ped;
    if (o->net) return onCar(*o, me, now);
    switch (o->what) {
    case playerorder::kCoords: {
        const Vector3 p = entity_view::coords(me, FALSE);
        const float d = std::hypot(p.x - o->v[0], p.y - o->v[1], p.z - o->v[2]);
        std::copy(o->v, o->v + 3, g.at);
        logf("order: the server puts us at %.1f %.1f %.1f, %.0f m away", o->v[0], o->v[1], o->v[2], d);
        run([](vimp::gamehost::EntityRef e, const float* v) { gh::place(e, v[0], v[1], v[2]); }, me, o->v);
        if (d > playerorder::kFar) g.hold.groundUntil = now + playerorder::kGroundMs;
        break;
    }
    case playerorder::kHeading:
        run([](vimp::gamehost::EntityRef e, const float* v) { gh::turn(e, v[0]); }, me, o->v);
        break;
    case playerorder::kFreeze:
        g.hold.asked = o->n != 0;
        logf("order: the server %s", o->n ? "holds us still" : "lets us move");
        break;
    case playerorder::kStars:
        g.stars.ask(o->n, now);
        logf("order: the server gives us %d stars", o->n);
        break;
    }
}

inline void step(Ped me, uint64_t now) {
    if (g.broken || !me.valid()) return;
    if (!g.cars.empty()) stepCars(me, now);
    namespace gh = vimp::gamehost::ped;
    const bool other = me != g.ped;
    g.ped = me;
    if (now < g.hold.groundUntil)
        run([](vimp::gamehost::EntityRef, const float* v) { gh::ask_ground(v[0], v[1], v[2]); }, me, g.at);
    if (const int h = g.hold.step(now, other); h >= 0) {
        const float on = static_cast<float>(h);
        run([](vimp::gamehost::EntityRef e, const float* v) { gh::hold(e, v[0] != 0); }, me, &on);
    }
    if (g.stars.want < 0) return;
    float have = 0;
    run([](vimp::gamehost::EntityRef e, const float* v) { *const_cast<float*>(v) = static_cast<float>(gh::stars(e)); }, me, &have);
    const float want = static_cast<float>(g.stars.want);
    switch (g.stars.step(static_cast<int>(have), now)) {
    case playerorder::Stars::kClear: run([](vimp::gamehost::EntityRef e, const float*) { gh::clear_stars(e); }, me); break;
    case playerorder::Stars::kRaise: run([](vimp::gamehost::EntityRef e, const float* v) { gh::raise_stars(e, static_cast<int>(v[0])); }, me, &want); break;
    default: break;
    }
}

// Off the server: a player it held still is free again.
inline void reset(Ped me) {
    if (!g.cars.empty()) stepCars(me, 0, true);
    const bool held = g.hold.held;
    g.hold = {}, g.stars = {};
    if (held && me.valid()) run([](vimp::gamehost::EntityRef e, const float*) { vimp::gamehost::ped::hold(e, false); }, me);
}

}  // namespace playerorders

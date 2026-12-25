// What a server script tells our game to do with our own player (playerorder.h), done with the game's functions.
// Included by vimp.cpp inside its namespace; log lines start "order:".
#pragma once
#include "playerorder.h"

namespace playerorders {

struct State {
    playerorder::Hold hold;
    playerorder::Stars stars;
    float at[3] = {0, 0, 0};  // where the ground is asked for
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

inline void onEvent(const std::string& args) {
    const auto o = playerorder::decode(args);
    const Ped me = pedread::local_ped();
    if (!o || g.broken || !me.valid()) return;
    const uint64_t now = GetTickCount64();
    namespace gh = vimp::gamehost::ped;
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
    const bool held = g.hold.held;
    g.hold = {}, g.stars = {};
    if (held && me.valid()) run([](vimp::gamehost::EntityRef e, const float*) { vimp::gamehost::ped::hold(e, false); }, me);
}

}  // namespace playerorders

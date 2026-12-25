// A player a script hides or makes see-through: unseen.h has the node and the rules. Ours: SetEntityVisible, SetEntityAlpha and
// ResetEntityAlpha on our own ped (scripts.h looked), told while the game agrees. Theirs: the copy, the weapons on it, its name
// tag and its map blip. Included by vimp.cpp after gearsync.h. Log: "unseen:" lines.
#pragma once

namespace unseensync {

struct Theirs {
    unseen::Look want;
    Ped ped{};  // the body the two below are of
    bool hid = false;
    uint8_t alpha = 255;
};
std::map<uint16_t, Theirs> g_theirs;
unseen::Asked g_asked;
unseen::Look g_said;
bool g_off = false;
int g_lines = 0;

bool fault(const char* what) {
    g_off = true;
    logf("unseen: off for this session: %s failed (guarded)", what);
    return false;
}
bool readOurs(Ped me, bool& visible, int& alpha) {
    __try {
        visible = ENTITY::IS_ENTITY_VISIBLE(me) != 0;
        alpha = ENTITY::GET_ENTITY_ALPHA(me);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool show(Entity e, bool on) {
    __try {
        if ((ENTITY::IS_ENTITY_VISIBLE(e) != 0) != on) ENTITY::SET_ENTITY_VISIBLE(e, on ? TRUE : FALSE);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool fade(Ped p, uint8_t alpha) {
    __try {
        if (alpha == 255) ENTITY::RESET_ENTITY_ALPHA(p);
        else ENTITY::SET_ENTITY_ALPHA(p, alpha, FALSE);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

// A script asked it of an entity, and the game has done it. visible: 0 or 1, -1 not said; alpha: 0 to 255, -1 not said.
void looked(Entity e, int visible, int alpha) {
    const Ped me = pedread::local_ped();
    if (!me.valid() || !(me == e)) return;
    unseen::Look& w = g_asked.of(pedId(me));
    if (visible >= 0) w.hidden = visible == 0;
    if (alpha >= 0) w.alpha = static_cast<uint8_t>(std::min(alpha, 255));
}

// Each frame.
void step(Ped me) {
    if (g_off || g_myId < 0) return;
    unseen::Look now;
    if (g_asked.any() && me.valid()) {
        bool visible = true;
        int alpha = 255;
        if (!readOurs(me, visible, alpha)) {
            fault("reading our ped");
            return;
        }
        now = g_asked.told(pedId(me), visible, alpha);
    }
    if (now == g_said) return;
    if (now.hidden != g_said.hidden && ++g_lines <= 60) logf("unseen: a script %s us; told", now.hidden ? "hid" : "showed");
    g_said = now;
    pushNode(static_cast<uint16_t>(g_myId), unseen::NODE_UNSEEN, unseen::write(now));
}

// A UNSEEN node from a player. false: not one.
bool onNode(uint16_t from, uint8_t node, const std::vector<uint8_t>& d) {
    if (node != unseen::NODE_UNSEEN) return false;
    unseen::Look l;
    if (unseen::read(d, l)) g_theirs[from].want = l;
    return true;
}

bool hidden(uint16_t id) {
    auto it = g_theirs.find(id);
    return it != g_theirs.end() && it->second.want.hidden && !g_off;
}

// Each frame, after the copy was driven: nothing before it in the frame shows a hidden one for long enough to be drawn.
void apply(uint16_t id, Remote& rm) {
    auto it = g_theirs.find(id);
    if (g_off || it == g_theirs.end() || rm.kind != ENTITY_PLAYER || id == kMirrorId || !entity_view::exists(rm.ped)) return;
    Theirs& t = it->second;
    if (!(t.ped == rm.ped)) t.ped = rm.ped, t.hid = false, t.alpha = 255;
    if (t.want.hidden || t.hid) {
        const bool first = t.want.hidden != t.hid, on = !t.want.hidden;
        t.hid = t.want.hidden;
        // One whose car is not here stays hidden for that (seatPed).
        if (!(on && rm.hiddenNoCar) && !show(rm.ped, on)) {
            fault("SET_ENTITY_VISIBLE");
            return;
        }
        for (int point : {0, gear::kBackPoints[0], gear::kBackPoints[1]}) {
            Entity o;
            if (gearsync::weaponObject(rm.ped, o, point) && o.valid()) show(o, on);
        }
        if (first && ++g_lines <= 60) logf("unseen: player %u (%s): its copy is %s", id, rm.name.c_str(), on ? "shown" : "hidden");
    }
    if (t.want.alpha != t.alpha) {
        t.alpha = t.want.alpha;
        if (!fade(rm.ped, t.alpha)) fault("SET_ENTITY_ALPHA");
    }
}

void forget(uint16_t id) { g_theirs.erase(id); }

// After WELCOME: what we say starts over with the new server.
void hello() {
    g_theirs.clear();
    g_said = unseen::Look{};
}

}  // namespace unseensync

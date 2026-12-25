// What a server script tells a player's own game to do with its player, or with a vehicle it runs: SetEntityCoords, SetEntityHeading,
// FreezeEntityPosition, SetPlayerWantedLevel and ClearPlayerWantedLevel, called on the server. Only the player's game
// can do them, so the server sends them there. The decisions only, with no game (playerorder_test.exe); the game side is
// playerorders.h.
//
// It travels as a script event (KIND_EVENT) named kEvent, which the server's own Lua sends (server/src/prelude.lua): a
// msgpack array of one string, `u8 what` and its data, little endian. A client that does not know it has no handler of
// that name, and does nothing.
#pragma once
#include <cmath>
#include <cstdint>
#include <cstring>
#include <optional>
#include <string>

namespace playerorder {

constexpr const char* kEvent = "__vimp_internal:player";

enum What : uint8_t {
    kCoords = 1,   // f32 x, y, z
    kHeading = 2,  // f32, as SetEntityHeading takes it
    kFreeze = 3,   // u8
    kStars = 4,    // u8, 0 to 5: 0 clears them
    kCarCoords = 5,   // u16 the vehicle's net id, f32 x, y, z
    kCarHeading = 6,  // u16 the vehicle's net id, f32
};

constexpr float kMapEdge = 20000.0f;  // m: nothing is farther from the middle of the map
constexpr int kMaxStars = 5;
constexpr float kFar = 150.0f;          // m: a move longer than this waits for the ground there
constexpr uint64_t kGroundMs = 1500;    // that wait: the player is held still, and the ground asked for
constexpr uint64_t kStarsEveryMs = 500; // between two tries at the stars
constexpr uint64_t kStarsForMs = 5000;  // then it is given up

struct Order {
    uint8_t what = 0;
    float v[3] = {0, 0, 0};  // kCoords, or kHeading in the first
    int n = 0;               // kFreeze, kStars
    uint16_t net = 0;        // kCarCoords, kCarHeading
};

// The string in the event's arguments: a msgpack array of one str or bin of less than 256 bytes.
inline std::optional<std::string> payload(const std::string& args) {
    const auto b = [&](size_t i) { return static_cast<uint8_t>(args[i]); };
    if (args.size() < 2 || b(0) != 0x91) return {};
    size_t at = 2, len = 0;
    if ((b(1) & 0xe0) == 0xa0) len = b(1) & 0x1f;
    else if ((b(1) == 0xd9 || b(1) == 0xc4) && args.size() > 2) len = b(2), at = 3;
    else return {};
    if (args.size() != at + len) return {};
    return args.substr(at);
}

// Bytes after the ones known are a newer server's.
inline std::optional<Order> decode(const std::string& args) {
    const auto p = payload(args);
    if (!p || p->empty()) return {};
    Order o;
    o.what = static_cast<uint8_t>((*p)[0]);
    const bool car = o.what == kCarCoords || o.what == kCarHeading;
    const size_t head = car ? 3 : 1;
    if (p->size() < head) return {};
    if (car) o.net = static_cast<uint16_t>(static_cast<uint8_t>((*p)[1]) | static_cast<uint8_t>((*p)[2]) << 8);
    const auto number = [&](int i) {
        std::memcpy(&o.v[i], p->data() + head + 4 * i, 4);
        return std::isfinite(o.v[i]);
    };
    switch (o.what) {
    case kCoords:
    case kCarCoords:
        if (p->size() < head + 12) return {};
        for (int i = 0; i < 3; ++i)
            if (!number(i) || std::fabs(o.v[i]) > kMapEdge) return {};
        return o;
    case kHeading:
    case kCarHeading:
        if (p->size() < head + 4 || !number(0)) return {};
        return o;
    case kFreeze:
    case kStars:
        if (p->size() < 2) return {};
        o.n = static_cast<uint8_t>((*p)[1]);
        if (o.what == kFreeze) o.n = o.n != 0;
        else if (o.n > kMaxStars) o.n = kMaxStars;
        return o;
    default: return {};
    }
}

// The stars asked for. The game raises them to a level at once, and has no way down but to clear them, which it does a
// moment later: so down is a clear, and then a raise once they are gone.
struct Stars {
    enum Do : uint8_t { kNothing, kClear, kRaise };
    int want = -1;  // -1: nothing asked
    uint64_t until = 0, next = 0;

    void ask(int n, uint64_t now) { want = n, until = now + kStarsForMs, next = now; }
    // Called each frame with the stars the game shows now.
    Do step(int have, uint64_t now) {
        if (want < 0) return kNothing;
        if (have == want || now >= until) {
            want = -1;
            return kNothing;
        }
        if (now < next) return kNothing;
        next = now + kStarsEveryMs;
        return have > want ? kClear : kRaise;
    }
};

// The player held still: by a script's order, until another; and for a moment after a long move.
struct Hold {
    bool asked = false;
    uint64_t groundUntil = 0;
    bool held = false;  // what the game was last told

    // 1: hold it now, 0: let it go, -1: as it is. `again`: a new body, which knows nothing of it.
    int step(uint64_t now, bool again = false) {
        const bool want = asked || now < groundUntil;
        if (want == held && !(again && want)) return -1;
        held = want;
        return want ? 1 : 0;
    }
};

// A vehicle of ours a script moved far, held still at its new place while the ground there loads. Where we are not near
// it no ground loads, so it is held until we are, or until it is no longer ours: another player's or the server's.
struct CarHold {
    uint16_t net = 0;
    float at[3] = {0, 0, 0};
    uint64_t until = 0;

    bool over(bool ours, float metres, uint64_t now) const { return !ours || (now >= until && metres <= kFar); }
};

}  // namespace playerorder

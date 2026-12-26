// New clothing items: a wardrobe item of a server's own, with a model and a picture of its own. No item, model or picture
// of the game is replaced. No game in here: every read, write and call goes through `Game`, so addon_clothes_test.cpp runs
// it on made-up memory. The game side is addon_clothes_game.h; the script function is RegisterClothingItem.
//
// The game keeps every wardrobe item in one list in memory, found by a 32-bit hash. An item has states (plain, tucked
// in, under a jacket...), and each state names a model and a picture. A new item is a copy of one of the game's under a
// hash of its own; then the copy's states are pointed at the server's files. The game makes the copy itself, with the
// function that fills its list, so nothing of the original is shared.
//
// Adapted from Modmee Character Editor (GPL-3.0), Copyright (c) the Modmee contributors,
// https://github.com/Modmee/modmee-character-editor, commit 08614ed: source/src/local_garment.inc (`cat_find`, `cat_in`:
// the list, the copy, the checks after it) and source/src/core/garment_name.hpp (the table of picture names, `dress`).
// Changed: written anew without its files, hosts and user interface. Modmee puts the models of clothes in the places of
// the game's spare cutscene models; here they have names of their own, which it does for whole characters
// (source/src/characters/trial_add.inc). Every state gets the server's model.
#pragma once

#include <cctype>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace addon_clothes {

// ---- names ----

// The game's 32-bit name hash.
inline uint32_t itemHash(const std::string& name) {
    uint32_t h = 0;
    for (const char c : name) {
        h += static_cast<uint8_t>(std::tolower(static_cast<unsigned char>(c)));
        h += h << 10;
        h ^= h >> 6;
    }
    h += h << 3;
    h ^= h >> 11;
    return h + (h << 15);
}

// The game's 64-bit key of a file's name, without its extension: MurmurHash3 x64 128 (public domain, Austin Appleby),
// seed 0, the first half, of the lower-case name.
inline uint64_t modelKey(const std::string& name) {
    constexpr uint64_t c1 = 0x87C37B91114253D5ull, c2 = 0x4CF5AD432745937Full;
    const auto turn = [](uint64_t v, int by) { return (v << by) | (v >> (64 - by)); };
    const auto mix = [](uint64_t v) {
        v = (v ^ (v >> 33)) * 0xFF51AFD7ED558CCDull;
        v = (v ^ (v >> 33)) * 0xC4CEB9FE1A85EC53ull;
        return v ^ (v >> 33);
    };
    std::string s = name;
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    const size_t whole = s.size() / 16 * 16;
    uint64_t h1 = 0, h2 = 0;
    for (size_t at = 0; at < whole; at += 16) {
        uint64_t k[2];
        std::memcpy(k, s.data() + at, sizeof k);
        h1 ^= turn(k[0] * c1, 31) * c2;
        h1 = (turn(h1, 27) + h2) * 5 + 0x52DCE729;
        h2 ^= turn(k[1] * c2, 33) * c1;
        h2 = (turn(h2, 31) + h1) * 5 + 0x38495AB5;
    }
    uint64_t rest[2] = {};
    std::memcpy(rest, s.data() + whole, s.size() - whole);
    h2 ^= turn(rest[1] * c2, 33) * c1;
    h1 ^= turn(rest[0] * c1, 31) * c2;
    h1 ^= s.size();
    h2 ^= s.size();
    h1 += h2;
    h2 += h1;
    h1 = mix(h1);
    h2 = mix(h2);
    return h1 + h2;
}

// A name that can be a file's in stream/addon/ and an item's.
inline bool goodName(const std::string& name) {
    if (name.empty() || name.size() > 64) return false;
    for (const char c : name)
        if (!(c >= 'a' && c <= 'z') && !(c >= '0' && c <= '9') && c != '_') return false;
    return true;
}

// ---- the game's memory ----

constexpr size_t kItem = 0x58, kState = 0xB8, kItemGroup = 0xD0;
constexpr uint32_t kMaxStates = 64, kMaxParts = 64;
constexpr uint8_t kFree = 0x80;  // the tag of an empty place, in both tables

// Pictures of the game's own that its plain, painted pieces name beside their colour picture.
constexpr uint64_t kPlainPicture = 0x2E67967223889F9Dull, kFlatNormal = 0x3AB6C12CF7DC2514ull, kPlainCloth = 0x1AE6110BB539EA97ull;
constexpr uint32_t kPaintedPalette = 0xFCEF23E3u;  // its row 0 leaves a picture's colours as they are

struct Request {
    uint32_t like = 0;     // the game's item that is copied
    uint32_t item = 0;     // the new one
    uint64_t model = 0;    // the key of the server's drawable dictionary
    uint64_t picture = 0;  // the key of the server's colour picture; 0: the copied item's stays
};

// Game: bool read(uint64_t at, void* to, size_t n); bool write(uint64_t at, const void* from, size_t n);
//   uint64_t items();                      where the pointer to the list of wardrobe items is
//   bool isModelPart(uint64_t vtable);     a named part of a state that can hold a model's key
//   uint64_t pictures(int kind);           the table of picture names (0 colour, 1 normal, 2 material), or 0
//   bool lockItems(); void unlockItems(); bool lockPictures(); void unlockPictures();
//   bool insert(const void* item); bool remove(uint32_t item);
template <typename Game> struct Adder {
    Game& game;

    template <typename T> bool get(uint64_t at, T& v) { return game.read(at, &v, sizeof v); }

    struct List {
        uint32_t count = 0, groups = 0;
        uint64_t rows = 0, table = 0;
    };

    bool list(List& l) {
        uint64_t at = 0;
        uint8_t ready = 0;
        return get(game.items(), at) && at && get(at + 0x0C, l.count) && get(at + 0x10, l.rows) && get(at + 0x18, l.groups) &&
               get(at + 0x20, l.table) && get(at + 0x28, ready) && ready == 1 && l.rows && l.table && l.count && l.count <= 1000000 &&
               l.groups && l.groups <= 200000 && (l.groups & (l.groups - 1)) == 0;
    }

    // The item's address, or 0. Groups of 16 places: a tag each, then { u32 hash, u32 row, u32 uses }.
    // bad: the table could not be read to its end.
    uint64_t find(const List& l, uint32_t item, bool& bad) {
        bad = false;
        for (uint32_t i = 0; i < l.groups; ++i) {
            uint8_t g[kItemGroup];
            if (!game.read(l.table + uint64_t{((item >> 7) + i) & (l.groups - 1)} * kItemGroup, g, sizeof g)) break;
            bool free = false;
            for (int k = 0; k < 16; ++k) {
                free = free || g[k] >= kFree;
                uint32_t place[2];
                std::memcpy(place, g + 16 + k * 12, sizeof place);
                if (g[k] != (item & 0x7F) || place[0] != item) continue;
                if (place[1] >= l.count) break;
                return l.rows + uint64_t{place[1]} * kItem;
            }
            if (free) return 0;
        }
        bad = true;
        return 0;
    }

    // ---- picture names ----
    // A worn piece's picture is looked up in a table of names first; without a row there the piece is left out.
    struct Name {
        uint64_t name, base, kind, items;
        uint16_t count, room;
        uint32_t aux;
        uint64_t x, y;
    };
    static_assert(sizeof(Name) == 0x38, "a picture's name is 56 bytes");
    static constexpr size_t kNameGroup = 16 + 16 * sizeof(Name);
    struct Names {
        uint32_t groups, count;
        uint64_t rows;
    };

    static uint32_t room(uint32_t groups) { return groups * 1392u / 100u; }  // where the game makes its table bigger

    bool names(uint64_t at, Names& n) {
        return at && get(at, n) && n.groups && n.groups <= 0x10000 && (n.groups & (n.groups - 1)) == 0 && n.rows && (n.rows & 15) == 0 &&
               n.count <= room(n.groups);
    }

    // The address of a name's row, or 0; then `group` and `place` are the first empty place on the way (place 16: none).
    uint64_t findName(const Names& n, uint64_t name, bool& bad, uint64_t& group, int& place) {
        bad = false;
        place = 16;
        for (uint32_t i = 0; i < n.groups; ++i) {
            const uint64_t at = n.rows + uint64_t{((static_cast<uint32_t>(name) >> 7) + i) & (n.groups - 1)} * kNameGroup;
            uint8_t tags[16];
            if (!game.read(at, tags, sizeof tags)) break;
            for (int k = 0; k < 16; ++k) {
                uint64_t found = 0;
                const uint64_t row = at + 16 + k * sizeof(Name);
                if (tags[k] == kFree && place == 16) group = at, place = k;
                if (tags[k] != (name & 0x7F)) continue;
                if (!get(row, found)) return bad = true, 0;
                if (found == name) return row;
            }
            if (place != 16) return 0;
        }
        bad = true;
        return 0;
    }

    bool hasName(int kind, uint64_t name) {
        Names n;
        bool bad = false;
        uint64_t group = 0;
        int place = 0;
        return names(game.pictures(kind), n) && findName(n, name, bad, group, place);
    }

    // A picture without variants, which is the only kind made here.
    static bool plain(const Name& r, uint64_t name) {
        return r.name == name && r.base == name && r.kind == 1 && !r.count && r.x == 0xFFFFFFFFFF000002ull && !r.y;
    }

    const char* addName(uint64_t name) {
        const uint64_t at = game.pictures(0);
        Names n;
        if (!names(at, n)) return "the game's picture names cannot be read";
        bool bad = false;
        uint64_t group = 0;
        int place = 0;
        Name r;
        if (const uint64_t row = findName(n, name, bad, group, place))
            return get(row, r) && plain(r, name) ? nullptr : "the picture's name is taken";
        if (bad) return "the game's picture names cannot be read";
        uint64_t otherGroup = 0;
        int otherPlace = 0;
        const uint64_t pattern = findName(n, kPlainPicture, bad, otherGroup, otherPlace);
        if (!pattern || !get(pattern, r) || !plain(r, kPlainPicture)) return "the game's picture names are not ready";
        if (n.count >= room(n.groups)) return "the game has no room for another picture";
        r.name = r.base = name;
        r.items = 0;
        r.room = 0;
        // The tag goes last: a search on another thread sees no row or the whole one.
        const uint32_t more = n.count + 1;
        const uint8_t tag = name & 0x7F;
        if (!game.write(group + 16 + place * sizeof(Name), &r, sizeof r) || !game.write(at + 4, &more, sizeof more))
            return "the picture's name could not be written";
        if (!game.write(group + place, &tag, 1)) {
            game.write(at + 4, &n.count, sizeof n.count);
            return "the picture's name could not be written";
        }
        return nullptr;
    }

    // ---- the item ----
    struct States {
        uint32_t count = 0;
        uint64_t at = 0;
        std::vector<uint8_t> bytes;
        template <typename T> T value(uint32_t state, size_t off) const {
            T v;
            std::memcpy(&v, bytes.data() + state * kState + off, sizeof v);
            return v;
        }
    };

    bool states(uint64_t item, States& s) {
        if (!get(item + 0x08, s.count) || !get(item + 0x10, s.at) || !s.at || !s.count || s.count > kMaxStates) return false;
        s.bytes.resize(s.count * kState);
        return game.read(s.at, s.bytes.data(), s.bytes.size());
    }

    // Where the key of one of `models` stands in these states: in the state itself, and in its named parts.
    bool places(const States& s, const std::vector<uint64_t>& models, std::vector<uint64_t>& out) {
        const auto has = [&](uint64_t key) {
            for (const uint64_t m : models)
                if (m == key) return true;
            return false;
        };
        for (uint32_t i = 0; i < s.count; ++i) {
            if (has(s.template value<uint64_t>(i, 0x08))) out.push_back(s.at + i * kState + 0x08);
            const uint64_t parts = s.template value<uint64_t>(i, 0x30);
            const uint16_t count = s.template value<uint16_t>(i, 0x38);
            if (!parts) continue;
            if (count > kMaxParts) return false;
            for (uint16_t p = 0; p < count; ++p) {
                uint64_t part = 0, vtable = 0, key = 0;
                if (!get(parts + p * 16 + 8, part)) return false;
                if (!part || !get(part, vtable) || !game.isModelPart(vtable)) continue;
                if (!get(part + 8, key)) return false;
                if (has(key)) out.push_back(part + 8);
            }
        }
        return true;
    }

    static std::vector<uint64_t> modelsOf(const States& s) {
        std::vector<uint64_t> out;
        for (uint32_t i = 0; i < s.count; ++i)
            if (const uint64_t m = s.template value<uint64_t>(i, 0x08)) out.push_back(m);
        return out;
    }

    // Already added, by this resource or by another one with the same name: the same model and picture, or not ours.
    const char* same(uint64_t item, const Request& r) {
        States s;
        if (!states(item, s)) return "the item cannot be read";
        for (uint32_t i = 0; i < s.count; ++i) {
            const uint64_t model = s.template value<uint64_t>(i, 0x08);
            if ((model && model != r.model) || (r.picture && s.template value<uint64_t>(i, 0x10) != r.picture)) return "the name is taken";
        }
        return nullptr;
    }

    const char* addItem(const Request& r) {
        List l;
        bool bad = false;
        if (!list(l)) return "not ready";
        if (const uint64_t there = find(l, r.item, bad)) return same(there, r);
        if (bad) return "not ready";
        const uint64_t like = find(l, r.like, bad);
        if (!like) return bad ? "not ready" : "unknown item";
        uint8_t row[kItem];
        States old;
        if (!game.read(like, row, sizeof row) || !states(like, old)) return "the copied item cannot be read";
        const std::vector<uint64_t> models = modelsOf(old);
        std::vector<uint64_t> before;
        if (models.empty()) return "the copied item has no model";
        if (!places(old, models, before)) return "the copied item cannot be read";

        // The game copies the row, its states and their parts. A picture has to be in the states before that.
        std::memcpy(row, &r.item, 4);
        std::vector<uint8_t> dressed = old.bytes;
        if (r.picture) {
            const bool flat = hasName(1, kFlatNormal), cloth = hasName(2, kPlainCloth);
            const bool untinted = old.template value<uint64_t>(0, 0x10) == kPlainPicture;
            for (uint32_t i = 0; i < old.count; ++i) {
                uint8_t* s = dressed.data() + i * kState;
                std::memcpy(s + 0x10, &r.picture, 8);
                if (flat) std::memcpy(s + 0x18, &kFlatNormal, 8);
                if (cloth) std::memcpy(s + 0x20, &kPlainCloth, 8);
            }
            const uint64_t at = reinterpret_cast<uintptr_t>(dressed.data());
            const uint32_t palette = untinted ? 0 : kPaintedPalette;
            std::memcpy(row + 0x10, &at, 8);
            std::memcpy(row + 0x1C, &palette, 4);
            std::memset(row + 0x20, palette ? 0 : 0xFF, 3);  // tints: 255 is "as the item above"
            std::memset(row + 0x24, 0, 4);                   // garment preset
        }
        if (!game.insert(row)) return "the game did not take the item";

        List now;
        const uint64_t added = list(now) ? find(now, r.item, bad) : 0;
        if (!added) return "the game did not take the item";
        const char* why = point(added, r, old, models, before);
        if (!why) why = keepAbove(added);
        if (why) game.remove(r.item);
        return why;
    }

    // The copy's models become the server's. Nothing is written unless the copy has places of its own for all of them.
    const char* point(uint64_t added, const Request& r, const States& old, const std::vector<uint64_t>& models,
                      const std::vector<uint64_t>& before) {
        States s;
        std::vector<uint64_t> own;
        if (!states(added, s) || s.count != old.count || !places(s, models, own) || own.size() != before.size())
            return "the copy is not like the item";
        for (const uint64_t a : own)
            for (const uint64_t b : before)
                if (a == b) return "the copy shares memory with the item";
        for (const uint64_t at : own) {
            uint64_t back = 0;
            if (!game.write(at, &r.model, 8) || !get(at, back) || back != r.model) return "the model could not be written";
        }
        return same(added, r);
    }

    // An item can take what it lacks from the item above it (its template). One more use keeps each of those in the list.
    const char* keepAbove(uint64_t item) {
        uint32_t seen[4] = {}, above = 0;
        if (!get(item + 0x04, above)) return "the copy cannot be read";
        for (int depth = 0; depth < 4 && above; ++depth) {
            for (const uint32_t s : seen)
                if (s == above) return nullptr;
            seen[depth] = above;
            List l;
            bool bad = false;
            uint8_t row[kItem];
            const uint64_t at = list(l) ? find(l, above, bad) : 0;
            if (!at || !game.read(at, row, sizeof row)) return nullptr;  // not in this list: nothing to keep
            if (!game.insert(reinterpret_cast<const void*>(at))) return "the game did not keep the item above";
            std::memcpy(&above, row + 4, 4);
        }
        return nullptr;
    }
};

// Null when the item is in the game's list, else why not. "not ready" and "unknown item" can change: the list fills
// while the game loads.
template <typename Game> const char* add(Game& game, const Request& r) {
    if (!r.item || !r.like || r.item == r.like || !r.model) return "bad argument";
    Adder<Game> adder{game};
    if (r.picture) {
        if (!game.lockPictures()) return "not ready";
        const char* why = adder.addName(r.picture);
        game.unlockPictures();
        if (why) return why;
    }
    if (!game.lockItems()) return "not ready";
    const char* why = adder.addItem(r);
    game.unlockItems();
    return why;
}

}  // namespace addon_clothes

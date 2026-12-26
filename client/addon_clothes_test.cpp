// addon_clothes.h without the game: a made-up list of wardrobe items and a made-up table of picture names.
#include "addon_clothes.h"

#include <cstdio>
#include <cstdlib>
#include <deque>
#include <map>

using namespace addon_clothes;

namespace {
int g_checks = 0;
void check(bool ok, const char* what) {
    ++g_checks;
    if (ok) return;
    std::printf("FAIL: %s\n", what);
    std::exit(1);
}
void says(const char* got, const char* want, const char* what) {
    check(want ? got && std::strcmp(got, want) == 0 : !got, what);
}

constexpr uint32_t kCoat = 0x20603C91, kAbove = 0x11223344, kNew = 0xA1B2C3D4;
constexpr uint64_t kCoatModel = 0x1111, kTucked = 0x2222, kOther = 0x3333, kModel = 0x9999, kPicture = 0x7777000000000123;
constexpr uint64_t kPartA = 0xAAAA, kPartOther = 0xBBBB;

using Adding = Adder<struct Fake>;

struct Fake {
    enum Fault { None, NotTaken, Shares, NoWrite } fault = None;
    alignas(16) uint8_t header[0x30] = {};
    uint64_t headerAt = reinterpret_cast<uintptr_t>(header);
    static constexpr uint32_t kGroups = 2;
    std::vector<uint8_t> table = std::vector<uint8_t>(kGroups * kItemGroup);
    std::vector<uint8_t> rows = std::vector<uint8_t>(64 * kItem);
    std::deque<std::vector<uint8_t>> heap;  // states and parts
    std::map<uint32_t, int> uses;
    int items_ = 0, pictures_ = 0, inserts = 0;
    bool unlocked = false;

    struct Table {
        uint32_t groups, count;
        uint64_t rows;
    } names[3] = {};
    std::vector<uint8_t> nameBytes[3];

    Fake() {
        for (uint32_t g = 0; g < kGroups; ++g) std::memset(table.data() + g * kItemGroup, kFree, 16);
        set(0x10, reinterpret_cast<uintptr_t>(rows.data()));
        set(0x18, kGroups);
        set(0x20, reinterpret_cast<uintptr_t>(table.data()));
        header[0x28] = 1;
        for (int k = 0; k < 3; ++k) {
            nameBytes[k].assign(2 * Adding::kNameGroup + 16, 0);
            const uint64_t at = (reinterpret_cast<uintptr_t>(nameBytes[k].data()) + 15) & ~15ull;
            names[k] = {2, 0, at};
            for (int g = 0; g < 2; ++g) std::memset(reinterpret_cast<void*>(at + g * Adding::kNameGroup), kFree, 16);
        }
        name(0, kPlainPicture);
        name(1, kFlatNormal);
        name(2, kPlainCloth);
        put(kAbove, 0, {{0, 0x51}});
        put(kCoat, kAbove, {{kCoatModel, 0x50}, {kTucked, 0x50}, {0, 0x50}});
    }
    template <typename T> void set(size_t at, T v) { std::memcpy(header + at, &v, sizeof v); }

    void name(int kind, uint64_t key) {
        Adding::Name r{key, key, 1, 0x1234, 0, 5, 0, 0xFFFFFFFFFF000002ull, 0};
        const uint64_t group = names[kind].rows + ((static_cast<uint32_t>(key) >> 7) & 1) * Adding::kNameGroup;
        const uint8_t tag = key & 0x7F;
        std::memcpy(reinterpret_cast<void*>(group + 16), &r, sizeof r);
        std::memcpy(reinterpret_cast<void*>(group), &tag, 1);
        names[kind].count = 1;
    }

    // An item whose states name a model and a picture. Each state has a part that names its model and one that does not.
    void put(uint32_t hash, uint32_t above, const std::vector<std::pair<uint64_t, uint64_t>>& looks) {
        std::vector<uint8_t> row(kItem), states(looks.size() * kState);
        for (size_t i = 0; i < looks.size(); ++i) {
            uint8_t* s = states.data() + i * kState;
            std::memcpy(s + 0x08, &looks[i].first, 8);
            std::memcpy(s + 0x10, &looks[i].second, 8);
            heap.emplace_back(4 * 16);
            uint64_t* part = reinterpret_cast<uint64_t*>(heap.back().data());
            part[0] = kPartA, part[1] = looks[i].first, part[2] = kPartOther, part[3] = looks[i].first;
            heap.emplace_back(2 * 16);
            uint64_t* list = reinterpret_cast<uint64_t*>(heap.back().data());
            list[1] = reinterpret_cast<uintptr_t>(part), list[3] = reinterpret_cast<uintptr_t>(part + 2);
            const uint64_t at = reinterpret_cast<uintptr_t>(list);
            const uint16_t n = 2;
            std::memcpy(s + 0x30, &at, 8);
            std::memcpy(s + 0x38, &n, 2);
        }
        const uint32_t n = static_cast<uint32_t>(looks.size());
        const uint64_t at = reinterpret_cast<uintptr_t>(states.data());
        std::memcpy(row.data(), &hash, 4);
        std::memcpy(row.data() + 4, &above, 4);
        std::memcpy(row.data() + 8, &n, 4);
        std::memcpy(row.data() + 0x10, &at, 8);
        const Fault was = fault;
        fault = None;
        items_ = 1;
        insert(row.data());
        items_ = 0;
        fault = was;
        inserts = 0;
    }

    uint64_t at(uint32_t hash) {
        Adding a{*this};
        Adding::List l;
        bool bad = false;
        return a.list(l) ? a.find(l, hash, bad) : 0;
    }
    uint64_t state(uint32_t hash, int i, size_t off) {
        uint64_t s = 0, v = 0;
        std::memcpy(&s, reinterpret_cast<void*>(at(hash) + 0x10), 8);
        std::memcpy(&v, reinterpret_cast<void*>(s + i * kState + off), 8);
        return v;
    }
    uint64_t part(uint32_t hash, int i, int p) {
        const uint64_t* list = reinterpret_cast<const uint64_t*>(state(hash, i, 0x30));
        return reinterpret_cast<const uint64_t*>(list[p * 2 + 1])[1];
    }

    // ---- what addon_clothes.h asks for
    bool read(uint64_t from, void* to, size_t n) { return from > 0x10000 && std::memcpy(to, reinterpret_cast<const void*>(from), n); }
    bool write(uint64_t to, const void* from, size_t n) {
        unlocked = unlocked || (!items_ && !pictures_);
        return fault != NoWrite && std::memcpy(reinterpret_cast<void*>(to), from, n);
    }
    uint64_t items() { return reinterpret_cast<uintptr_t>(&headerAt); }
    bool isModelPart(uint64_t vtable) { return vtable == kPartA; }
    uint64_t pictures(int kind) { return reinterpret_cast<uintptr_t>(&names[kind]); }
    bool lockItems() { return ++items_; }
    void unlockItems() { --items_; }
    bool lockPictures() { return ++pictures_; }
    void unlockPictures() { --pictures_; }

    // As the game's: one more use of an item it has, else a deep copy.
    bool insert(const void* item) {
        unlocked = unlocked || !items_;
        ++inserts;
        if (fault == NotTaken) return true;
        uint32_t hash = 0, count = 0, n = 0;
        uint64_t from = 0;
        const uint8_t* row = static_cast<const uint8_t*>(item);
        std::memcpy(&hash, row, 4);
        if (uses[hash]++) return true;
        std::memcpy(&n, row + 8, 4);
        std::memcpy(&from, row + 0x10, 8);
        std::memcpy(&count, header + 0x0C, 4);
        uint8_t* to = rows.data() + count * kItem;
        std::memcpy(to, row, kItem);
        heap.emplace_back(reinterpret_cast<const uint8_t*>(from), reinterpret_cast<const uint8_t*>(from) + n * kState);
        uint8_t* states = heap.back().data();
        for (uint32_t i = 0; i < n && fault != Shares; ++i) {
            uint64_t* listAt = reinterpret_cast<uint64_t*>(states + i * kState + 0x30);
            const uint64_t* old = reinterpret_cast<const uint64_t*>(*listAt);
            heap.emplace_back(2 * 16);
            uint64_t* list = reinterpret_cast<uint64_t*>(heap.back().data());
            for (int p = 0; p < 2; ++p) {
                const uint8_t* o = reinterpret_cast<const uint8_t*>(old[p * 2 + 1]);
                heap.emplace_back(o, o + 16);
                list[p * 2 + 1] = reinterpret_cast<uintptr_t>(heap.back().data());
            }
            *listAt = reinterpret_cast<uintptr_t>(list);
        }
        const uint64_t statesAt = reinterpret_cast<uintptr_t>(states);
        std::memcpy(to + 0x10, &statesAt, 8);
        uint8_t* g = table.data() + ((hash >> 7) & (kGroups - 1)) * kItemGroup;
        int k = 0;
        while (g[k] != kFree) ++k;
        g[k] = hash & 0x7F;
        std::memcpy(g + 16 + k * 12, &hash, 4);
        std::memcpy(g + 16 + k * 12 + 4, &count, 4);
        set(0x0C, count + 1);
        return true;
    }
    bool remove(uint32_t hash) {
        uses.erase(hash);
        for (uint32_t g = 0; g < kGroups; ++g)
            for (int k = 0; k < 16; ++k) {
                uint8_t* group = table.data() + g * kItemGroup;
                if (group[k] != kFree && std::memcmp(group + 16 + k * 12, &hash, 4) == 0) group[k] = kFree;
            }
        return true;
    }
};

void done(Fake& f) {
    check(!f.items_ && !f.pictures_, "every lock is given back");
    check(!f.unlocked, "nothing is changed without a lock");
    check(f.state(kCoat, 0, 0x08) == kCoatModel && f.state(kCoat, 1, 0x08) == kTucked && f.state(kCoat, 0, 0x10) == 0x50 &&
              f.part(kCoat, 0, 0) == kCoatModel && f.part(kCoat, 1, 0) == kTucked,
          "the game's own item is as it was");
}

const Request kThobe{kCoat, kNew, kModel, kPicture};
}  // namespace

int main() {
    check(itemHash("adder") == 0xB779A091 && itemHash("Adder") == 0xB779A091, "the game's name hash");
    check(modelKey("phoenix") == 0x7D409A35DAD5745Bull && modelKey("BMX") == 0x70D54E4D43616BCBull, "the key of a short name");
    check(modelKey("a_m_m_aa_corporate_formal_mixed_high_00") == 0x37E46824DE0001A9ull, "the key of a long name");
    check(goodName("kingdom_thobe_01"), "a good name");
    for (const char* bad : {"", "Thobe", "a b", "../a", "a+hi", "a.zdd"}) check(!goodName(bad), bad);

    {
        Fake f;
        says(add(f, kThobe), nullptr, "a new item");
        check(f.state(kNew, 0, 0x08) == kModel && f.state(kNew, 1, 0x08) == kModel, "its states draw the server's model");
        check(f.state(kNew, 2, 0x08) == 0, "a state that draws nothing still draws nothing");
        check(f.part(kNew, 0, 0) == kModel && f.part(kNew, 0, 1) == kCoatModel, "only the parts that hold models change");
        check(f.state(kNew, 0, 0x10) == kPicture && f.state(kNew, 0, 0x18) == kFlatNormal && f.state(kNew, 2, 0x20) == kPlainCloth,
              "its states show the server's picture on plain cloth");
        uint32_t palette = 0;
        std::memcpy(&palette, reinterpret_cast<void*>(f.at(kNew) + 0x1C), 4);
        check(palette == kPaintedPalette, "nothing tints the picture");
        check(f.uses[kAbove] == 2 && f.uses[kCoat] == 1, "the item above stays in the list");
        Adding a{f};
        check(a.hasName(0, kPicture) && a.hasName(0, kPlainPicture) && f.names[0].count == 2, "the picture has a name");
        done(f);
        // Again, as a resource that starts anew does.
        says(add(f, kThobe), nullptr, "the same item again");
        check(f.uses[kNew] == 1 && f.names[0].count == 2, "it is not added twice");
        Request other = kThobe;
        other.model = kOther;
        says(add(f, other), "the name is taken", "another model under its name");
        done(f);
    }
    {
        Fake f;
        Request r = kThobe;
        r.picture = 0;
        says(add(f, r), nullptr, "without a picture");
        check(f.state(kNew, 0, 0x08) == kModel && f.state(kNew, 0, 0x10) == 0x50 && f.names[0].count == 1, "the copied item's picture stays");
        done(f);
    }
    {
        Fake f;
        Request r = kThobe;
        r.like = 0x55555555;
        says(add(f, r), "unknown item", "like an item the game has not");
        r = kThobe;
        r.item = kCoat;
        says(add(f, r), "bad argument", "over the item itself");
        r.item = kAbove;
        says(add(f, r), "the name is taken", "over another item of the game");
        check(f.inserts == 0, "the game's list is not touched");
        done(f);
        f.header[0x28] = 0;
        says(add(f, kThobe), "not ready", "before the game has read its items");
        f.header[0x28] = 1;
        done(f);
    }
    for (const auto& [fault, why] : {std::pair{Fake::NotTaken, "the game did not take the item"}, std::pair{Fake::Shares, "the copy shares memory with the item"}}) {
        Fake f;
        f.fault = fault;
        says(add(f, kThobe), why, why);
        check(!f.at(kNew), "nothing is left in the list");
        done(f);
    }
    {
        Fake f;
        f.fault = Fake::NoWrite;
        Request r = kThobe;
        r.picture = 0;
        says(add(f, r), "the model could not be written", "memory that cannot be written");
        check(!f.at(kNew), "nothing is left in the list");
        done(f);
    }
    {
        Fake f;
        f.names[0].count = Adding::room(2);
        says(add(f, kThobe), "the game has no room for another picture", "a full table of pictures");
        std::memset(reinterpret_cast<void*>(f.names[0].rows), kFree, 16);
        std::memset(reinterpret_cast<void*>(f.names[0].rows + Adding::kNameGroup), kFree, 16);
        says(add(f, kThobe), "the game's picture names are not ready", "no picture to go by");
        check(!f.at(kNew) && f.inserts == 0, "the list is not touched");
        done(f);
    }
    std::printf("addon_clothes_test: %d checks passed\n", g_checks);
}

// addon_clothes.h in the game (1.0.2.1): its memory, its locks and the functions that fill its list of wardrobe items.
// docs/ENGINE-ADDRESSES.md, "New clothing items". Not a network module. Called on the game's script thread.
// vimp.cpp includes addon_clothes.h at its top and this file after outfitsync.h, whose image base and checks it uses:
// where no piece can be put on, no new one is made.
#pragma once

namespace clothes_game {

constexpr uint32_t kListRva = 0x0AB566B0, kItemsRva = 0x0AB566C0, kItemsLockRva = 0x098D4618;
constexpr uint32_t kInsertRva = 0x03E4A090, kRemoveRva = 0x03E4A410;
constexpr uint32_t kPartRvaA = 0x0655B740, kPartRvaB = 0x0655B780;
constexpr uint32_t kPictureManagerRva = 0x09DC62C8, kPicturesLockRva = 0x0764A7A8;

// Not called: the game's own code for the layouts used here has to be the one they were read from.
const GameFn kNameInsertFn = {0x02582010, {0x41, 0x57, 0x41, 0x56, 0x41, 0x55, 0x41, 0x54, 0x56, 0x57, 0x55, 0x53, 0x48, 0x81, 0xEC, 0x88}, "picture names' insert"};
const GameFn kNameFindFn = {0x0257FFC0, {0x56, 0x57, 0x48, 0x85, 0xC9, 0x74, 0x71, 0x41, 0xB9, 0xFF, 0xFF, 0xFF, 0xFF, 0x85, 0xD2, 0x74}, "picture names' search"};

// Plain helpers: no __try beside an object with a destructor.
inline bool copyGuarded(void* to, const void* from, size_t n) {
    __try {
        std::memcpy(to, from, n);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
inline bool lockGuarded(uintptr_t fn, uintptr_t lock) {
    __try {
        reinterpret_cast<void (*)(void*)>(fn)(reinterpret_cast<void*>(lock));
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
inline bool insertGuarded(uintptr_t fn, const void* item) {  // u8: the body type, 0 for people
    __try {
        reinterpret_cast<void (*)(uint8_t, const void*)>(fn)(0, item);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
inline bool removeGuarded(uintptr_t fn, uintptr_t list, uint32_t item) {
    __try {
        reinterpret_cast<void (*)(void*, uint8_t, uint32_t)>(fn)(reinterpret_cast<void*>(list), 0, item);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

struct GameMemory {
    uintptr_t base;
    bool faulted = false;

    static bool sane(uint64_t at) { return at > 0x10000 && at < 0x7FFFFFFFFFFFull; }
    bool read(uint64_t at, void* to, size_t n) { return sane(at) && copyGuarded(to, reinterpret_cast<const void*>(at), n); }
    bool write(uint64_t at, const void* from, size_t n) { return sane(at) && copyGuarded(reinterpret_cast<void*>(at), from, n); }
    uint64_t items() const { return base + kItemsRva; }
    bool isModelPart(uint64_t vtable) const { return vtable == base + kPartRvaA || vtable == base + kPartRvaB; }
    uint64_t pictures(int kind) {
        uint64_t manager = 0;
        return read(base + kPictureManagerRva, &manager, 8) && manager ? manager + 0x10 + kind * 0x10 : 0;
    }
    bool ran(bool ok) { return faulted = faulted || !ok, ok; }
    bool lockItems() { return ran(lockGuarded(base + osync::kLockEnter.rva, base + kItemsLockRva)); }
    void unlockItems() { ran(lockGuarded(base + osync::kLockLeave.rva, base + kItemsLockRva)); }
    bool lockPictures() { return ran(lockGuarded(base + osync::kLockEnter.rva, base + kPicturesLockRva)); }
    void unlockPictures() { ran(lockGuarded(base + osync::kLockLeave.rva, base + kPicturesLockRva)); }
    bool insert(const void* item) { return ran(insertGuarded(base + kInsertRva, item)); }
    bool remove(uint32_t item) { return ran(removeGuarded(base + kRemoveRva, base + kListRva, item)); }
};

// Null when the item can be worn, else why not. A fault inside the game ends it for the session.
inline const char* registerItem(const std::string& name, uint32_t like, uint64_t picture, uint32_t& item) {
    static int state = -1;  // -1 not looked at yet, 0 off, 1 on
    static uintptr_t base = 0;
    if (state < 0) {
        state = 0;
        const char* wrong = !osync::on() ? "outfit code" : ::vimp::gamehost::runtime_info().game_build_stamp() != 1794606036u ? "game build" : nullptr;
        base = osync::g_base;
        for (const GameFn* f : {&kNameInsertFn, &kNameFindFn})
            if (!wrong && !headMatches(base, *f)) wrong = f->what;
        if (wrong) {
            logf("clothes: new items off: the %s is not the one of 1.0.2.1", wrong);
        } else {
            logf("clothes: new items on (list insert: %s; remove: %s)", headText(base, kInsertRva).c_str(), headText(base, kRemoveRva).c_str());
            state = 1;
        }
    }
    if (state != 1) return "not available";
    if (!addon_clothes::goodName(name)) return "bad argument";
    GameMemory game{base};
    const addon_clothes::Request r{like, addon_clothes::itemHash(name), addon_clothes::modelKey(name), picture};
    const char* why = addon_clothes::add(game, r);
    if (game.faulted) {
        state = 0;
        logf("clothes: '%s': a fault inside the game; no more new items in this session", name.c_str());
        return "not available";
    }
    if (why) {
        static std::string last;  // a script asks again until the list is ready
        const std::string line = name + ": " + why;
        if (line != last) logf("clothes: item '%s' (%08X, like %08X) not added: %s", name.c_str(), r.item, like, why);
        last = line;
        return why;
    }
    item = r.item;
    logf("clothes: item '%s' (%08X) is in the game's list: like %08X, model %016llX, picture %016llX", name.c_str(), r.item, like,
         static_cast<unsigned long long>(r.model), static_cast<unsigned long long>(picture));
    return nullptr;
}

}  // namespace clothes_game

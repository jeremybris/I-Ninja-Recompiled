// The game's cheats as switches. On the console a cheat is a button code entered in the pause menu; the pause
// menu's script, PauseMenu_Cheats, checks the codes and keeps the cheats that are on as bits of a script global.
// Here each cheat is a row of the Cheats menu, and this file makes the game follow the rows.
//
// While the pause menu is up its script is waiting between two passes of its loop, so a change is handed to the
// script itself: it is sent through the function a completed code runs, which switches the cheat, plays the
// sound and shows the message. With no pause menu the same is done here, as far as the script's function is
// simple: the bit, the values it sets and the message it sends. Complete Mission is not simple, and waits for
// the pause menu. A code entered by hand in the pause menu still works, and its row follows it.
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "app/app.h"
#include "core/host.h"
#include "kernel/memory.h"
#include "xdk/hle.h"

#include "port.h"

bool g_cheat_big_heads = false;
bool g_cheat_infinite_rage = false;
bool g_cheat_infinite_ammo = false;
bool g_cheat_infinite_continues = false;

namespace {

constexpr uint32_t kHandles = 0x151AE4;   // the live script objects: 512 of {handle, object}
constexpr uint32_t kGlobals = 0x152AE8;   // the script globals
constexpr uint32_t kCheatBits = 0x45;     // global: the cheats that are on
constexpr uint32_t kNotInMission = 0x5D;  // global: not 0 in a hub
constexpr uint32_t kStore = 0x15C3D0;     // the game's values, where the natives below read and write
// script natives, fn(object, args) or fn(object, result, args)
constexpr uint32_t kSetValue = 0x393E0, kSetFlag = 0x39400, kGetValue = 0x39430, kSendToAll = 0x3B820, kChangeLevel = 0x3C070;
// a script object: its script, where it runs on from, its call stack and its variables
constexpr uint32_t kScript = 0x1A8, kPc = 0x1AC, kStack = 0x1B0, kVars = 0x1B4;
constexpr uint32_t kLow = 0x10000, kHigh = 0x4000000;

enum : uint32_t { kRage = 2, kAmmo = 4, kContinues = 0x20, kMission = 0x80, kSword = 0x100, kHeads = 0x200 };

struct Cheat {
    const char* label;
    const char* help;
    uint32_t bit;
    bool* on;  // null: it is done once and its row goes back to Off
};
const Cheat kCheats[] = {
    {"Big Heads", "Characters have big heads.", kHeads, &g_cheat_big_heads},
    {"Infinite Rage", "The rage meter stays full.", kRage, &g_cheat_infinite_rage},
    {"Infinite Ammo", "Shurikens and darts do not run out.", kAmmo, &g_cheat_infinite_ammo},
    {"Infinite Continues", "Continues do not run out.", kContinues, &g_cheat_infinite_continues},
    {"Sword Upgrade", "Upgrades the sword by one level, then goes back to Off.", kSword, nullptr},
    {"Complete Mission", "Completes the mission you are in, once you pause in a normal mission. Then goes back to Off.", kMission,
     nullptr},
};
constexpr int kCount = int(sizeof(kCheats) / sizeof(kCheats[0]));

std::atomic<bool> g_asked[kCount];  // a row changed in a menu: the game has yet to follow
std::atomic<bool> g_once[kCount];   // a cheat that is done once, waiting to be done
std::atomic<bool> g_frame{false};   // a pass of the main loop began: the cheats are looked at once in it
std::atomic<int> g_again{0};        // passes until the values of the cheats that are on are set again
uint32_t g_heads = 0;               // the Big Heads bit as the heads were last told of it
int g_heads_wait = 0;
uint32_t g_strings = 0;             // guest memory: an argument block, then the names messages go to

uint32_t& U32(uint8_t* base, uint32_t at) { return *(uint32_t*)(base + at); }
bool Inside(uint32_t p) { return p >= kLow && p < kHigh; }

void Log(const char* what, uint32_t a = 0, uint32_t b = 0) {
    static const bool on = std::getenv("ININJA_CHEATS_LOG") != nullptr;
    static FILE* f = on ? std::fopen("cheats.log", "w") : nullptr;
    static const auto start = std::chrono::steady_clock::now();
    if (!f) return;
    std::fprintf(f, "%7.2f %s %X %X\n", std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count(), what, a, b);
    std::fflush(f);
}

// the live object running the script of that name, 0 when there is none
uint32_t Find(uint8_t* base, const char* name) {
    for (uint32_t i = 0; i < 512; i++) {
        uint32_t handle = U32(base, kHandles + i * 8), object = U32(base, kHandles + i * 8 + 4);
        if (!handle || !Inside(object)) continue;
        uint32_t script = U32(base, object + kScript);
        if (!Inside(script)) continue;
        uint32_t text = U32(base, script + 4);
        if (Inside(text) && !std::strcmp((const char*)base + text, name)) return object;
    }
    return 0;
}

// The pause menu's cheat script between two passes of its loop: wait a frame, jump back, and after the loop
// another wait. Nowhere else does it stand like that, so a change is not handed over twice.
bool Waiting(uint8_t* base, uint32_t object) {
    uint32_t pc = U32(base, object + kPc);
    return Inside(pc) && U32(base, pc - 4) == 0x47000000 && U32(base, pc) >> 16 == 0x78FF && U32(base, pc + 4) == 0x47000002;
}

// Where the script's code check ends when a code is complete: bit and message into the variables of the function
// that switches a cheat, and the call of it. The message of a cheat is found where the loop sets it for the check.
struct Code {
    uint32_t done = 0, message = 0;
};
Code Locate(uint8_t* base, uint32_t object, uint32_t bit) {
    Code out;
    uint32_t script = U32(base, object + kScript);
    uint32_t first = U32(base, script + 0xC), entry = U32(base, script + 8);
    if (!Inside(first) || !Inside(entry) || entry < first || entry - first > 0x4000) return out;
    for (uint32_t at = first; at < entry; at += 4)
        if (U32(base, at) == 0x0A27002D && U32(base, at + 4) == 0x0A280030 && U32(base, at + 8) == 0x7EFF0000) out.done = at;
    for (uint32_t at = entry; at < entry + 0x800 && host::Readable(base + at, 16); at += 4) {
        uint32_t next = 0;
        if (U32(base, at) == 0x5A2D0000 && U32(base, at + 4) == bit) next = at + 8;
        else if (bit < 0x100 && U32(base, at) == (0x322D0000 | bit)) next = at + 4;
        if (next && U32(base, next) == 0x5A300000) out.message = U32(base, next + 4);
    }
    return out;
}

// the script runs the end of its code check for that cheat when it next runs, and then goes on where it was
bool HandOver(uint8_t* base, uint32_t object, uint32_t bit) {
    Code code = Locate(base, object, bit);
    uint32_t vars = U32(base, object + kVars), stack = U32(base, object + kStack);
    if (!code.done || !Inside(vars) || !Inside(stack)) return false;
    U32(base, vars + 0x2D * 4) = bit;
    U32(base, vars + 0x30 * 4) = code.message;
    U32(base, stack) = U32(base, object + kPc);
    U32(base, object + kStack) = stack + 4;
    U32(base, object + kPc) = code.done;
    Log("handed over", bit, code.message);
    return true;
}

void Call(X86Context& ctx, uint8_t* base, uint32_t object, uint32_t fn, uint32_t a0, uint32_t a1) {
    U32(base, g_strings) = a0;
    U32(base, g_strings + 4) = a1;
    kernel::CallGuest(ctx, fn, {object, g_strings});
}
uint32_t Value(X86Context& ctx, uint8_t* base, uint32_t object, uint32_t which) {
    U32(base, g_strings) = which;
    kernel::CallGuest(ctx, kGetValue, {object, g_strings + 8, g_strings});
    return U32(base, g_strings + 8);
}
uint32_t Name(uint8_t* base, int n, const char* text) {
    uint32_t at = g_strings + 0x20 + n * 0x20;
    std::strcpy((char*)base + at, text);
    return at;
}

// what the script's function sets when a cheat goes on or off, besides the bit
void Values(X86Context& ctx, uint8_t* base, uint32_t object, uint32_t bit, bool on) {
    if (bit == kRage) {
        if (on) {
            Call(ctx, base, object, kSetValue, 0x1A, 0x400);
            Call(ctx, base, object, kSetValue, 0x19, 0x400);
            Call(ctx, base, object, kSetValue, 0x46, 4);
        } else Call(ctx, base, object, kSetValue, 0x19, 0);
    } else if (bit == kAmmo) {
        if (!on || !Find(base, "DisableShurikenAndDartsCheat")) {  // a mission without them keeps it so
            Call(ctx, base, object, kSetValue, 0x16, on ? 20 : 0);
            Call(ctx, base, object, kSetValue, 0x14, on ? 20 : 0);
        }
        if (on) {
            Call(ctx, base, object, kSetFlag, 0x5C, 1);
            Call(ctx, base, object, kSetFlag, 0x5D, 1);
        }
    }
}

// a cheat switched with no pause menu up
void Switch(X86Context& ctx, uint8_t* base, uint32_t object, uint32_t bit, bool on) {
    uint32_t& bits = U32(base, kGlobals + kCheatBits * 4);
    bits = on ? bits | bit : bits & ~bit;
    Values(ctx, base, object, bit, on);
}

// The heads read the bit when they are made, and again when they get this message. The pause menu's script
// sends it as the menu closes, which the heads do not take, so it is sent once the game runs again.
void TellHeads(X86Context& ctx, uint8_t* base, uint32_t object, uint32_t bits) {
    if ((bits & kHeads) == g_heads) {
        g_heads_wait = 0;
    } else if (++g_heads_wait > 10) {
        Call(ctx, base, object, kSendToAll, Name(base, 0, "NinjaHead"), 0x36);
        Log("heads told", bits);
        g_heads = bits & kHeads;
        g_heads_wait = 0;
    }
}

// false when the pause menu's script is the one running now: its state is looked at from another object
bool Look(X86Context& ctx, uint8_t* base, uint32_t object) {
    if (!U32(base, kStore)) return true;  // the game has not started yet
    if (!g_strings) {
        g_strings = mem::AllocSystem(0x100);
        std::memset(base + g_strings, 0, 0x100);
    }
    uint32_t menu = Find(base, "PauseMenu_Cheats");
    if (menu && menu == object) return false;
    if (menu && !Waiting(base, menu)) return true;  // it is busy, perhaps with what it was handed
    uint32_t bits = U32(base, kGlobals + kCheatBits * 4);
    static uint32_t logged = 0, sword = 0, hub = 2;
    if (uint32_t now = U32(base, kGlobals + kNotInMission * 4); now != hub) Log("not in a mission", hub = now);
    static const bool logging = std::getenv("ININJA_CHEATS_LOG") != nullptr;
    if (bits != logged) Log("bits", logged = bits, menu);
    if (logging)
        if (uint32_t level = Value(ctx, base, object, 0x11); level != sword) Log("sword level", sword = level);
    bool save = false, again = g_again > 0 && --g_again == 0;
    for (int i = 0; i < kCount; i++) {
        const Cheat& c = kCheats[i];
        if (!c.on) continue;
        bool have = (bits & c.bit) != 0;
        if (have == *c.on) {
            g_asked[i] = false;
            if (have && again && !menu) Values(ctx, base, object, c.bit, true);
        } else if (menu && !g_asked[i]) {  // a code entered by hand
            *c.on = have;
            save = true;
            Log("by hand", c.bit, have);
        } else if (menu) {
            if (HandOver(base, menu, c.bit)) return true;
        } else {
            Log("switched", c.bit, *c.on);
            Switch(ctx, base, object, c.bit, *c.on);
        }
    }
    if (save) app::Save();
    if (!menu) TellHeads(ctx, base, object, U32(base, kGlobals + kCheatBits * 4));
    for (int i = 0; i < kCount; i++) {
        const Cheat& c = kCheats[i];
        if (c.on || !g_once[i]) continue;
        // the script takes these two in a game's pause menu alone, its variable 0, and the mission one in a mission
        bool in_game = menu && Inside(U32(base, menu + kVars)) && U32(base, U32(base, menu + kVars)) != 0;
        if (c.bit == kMission) {
            if (!in_game || U32(base, kGlobals + kNotInMission * 4) || RecompRowsShown()) continue;
            if (HandOver(base, menu, c.bit)) g_once[i] = false;
            return true;
        }
        if (menu) {
            if (!in_game) continue;
            if (HandOver(base, menu, c.bit)) g_once[i] = false;
            return true;
        }
        if (!Find(base, "Ninja")) continue;  // nobody to hold it yet
        uint32_t level = Value(ctx, base, object, 0x11);
        Call(ctx, base, object, kSetValue, 0x11, level < 5 ? level + 1 : 5);
        Call(ctx, base, object, kSendToAll, Name(base, 1, "Ninja"), 0x23);
        Call(ctx, base, object, kSendToAll, Name(base, 2, "NinjaSword"), 0x36);
        g_once[i] = false;
    }
    return true;
}

// ININJA_CHEATS="45:0 60:4" changes that row of the Cheats menu at that second after the start, to test with
void Test() {
    static const char* s = std::getenv("ININJA_CHEATS");
    static const auto start = std::chrono::steady_clock::now();
    if (!s || !*s) return;
    char* end = nullptr;
    double at = std::strtod(s, &end);
    if (end == s || *end != ':') {
        s = nullptr;
        return;
    }
    if (std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count() < at) return;
    cheats::Change(std::atoi(end + 1), 0);
    s = end + 1;
    while (*s && *s != ' ') s++;
    while (*s == ' ') s++;
}

}  // namespace

namespace cheats {

int Count() { return kCount; }
const char* Label(int i) { return kCheats[i].label; }
const char* Help(int i) { return kCheats[i].help; }
bool On(int i) { return kCheats[i].on ? *kCheats[i].on : g_once[i].load(); }

void Change(int i, int dir) {
    if (i < 0 || i >= kCount) return;
    bool on = dir < 0 ? true : dir > 0 ? false : !On(i);  // On is the left column, as in the game
    if (on == On(i)) return;
    if (kCheats[i].on) {
        *kCheats[i].on = on;
        g_asked[i] = true;
    } else g_once[i] = on;
}

}  // namespace cheats

// The first person view (left trigger, standing still). The Camera script's variable 0x55 is 0x100 while that
// view is up and 0 in the normal one, also when the trigger is held and the view does not change (running).
// The controller is read on another thread.
static std::atomic<bool> g_first_person{false};
bool FirstPerson() { return g_first_person.load(std::memory_order_relaxed); }

static void View(uint8_t* base) {
    constexpr uint32_t kViewVar = 0x55, kFirstPersonView = 0x100;
    bool first = false;
    if (uint32_t camera = Find(base, "Camera")) {
        uint32_t vars = U32(base, camera + kVars);
        first = Inside(vars) && U32(base, vars + kViewVar * 4) == kFirstPersonView;
    }
    if (first != g_first_person.load(std::memory_order_relaxed)) Log(first ? "first person" : "third person", 0, 0);
    g_first_person.store(first, std::memory_order_relaxed);
}

void CheatsFrame(uint8_t* base) {
    View(base);
    static const auto start = std::chrono::steady_clock::now();
    // ININJA_MEMDUMP="32,36": guest memory to memdump0.bin, memdump1.bin at those seconds after the start
    static const char* dump = std::getenv("ININJA_MEMDUMP");
    static int dumps = 0;
    if (dump && std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count() > std::atof(dump)) {
        char name[32];
        std::snprintf(name, sizeof name, "memdump%d.bin", dumps++);
        if (FILE* d = std::fopen(name, "wb")) {
            static const uint8_t zero[4096] = {};
            for (uint32_t a = 0; a < kHigh; a += 4096) std::fwrite(host::Readable(base + a, 4096) ? base + a : zero, 1, 4096, d);
            std::fclose(d);
        }
        dump = std::strchr(dump, ',');
        if (dump) dump++;
    }
    static bool first = true;
    if (first) {  // cheats kept in the settings are asked for, not taken for codes entered by hand
        first = false;
        for (int i = 0; i < kCount; i++)
            if (kCheats[i].on && *kCheats[i].on) g_asked[i] = true;
    }
    Test();
    g_frame = true;
}

// before each native call of the script interpreter: ctx.eax is the function
void CheatsNative(X86Context& ctx, uint8_t* base, uint32_t object) {
    if (ctx.eax == kChangeLevel) g_again = 180;  // a loaded save or a new game brings its own values
    if (!g_frame) return;
    uint32_t eax = ctx.eax, ecx = ctx.ecx, edx = ctx.edx;
    if (Look(ctx, base, object)) g_frame = false;
    ctx.eax = eax, ctx.ecx = ecx, ctx.edx = edx;
}

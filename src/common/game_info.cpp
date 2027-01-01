#include "app/app.h"
#include "core/input.h"
#include "../game/port.h"

#include "core/host.h"

#include <chrono>
#include <cstdlib>
#include <string>
#include <vector>

#include <toml++/toml.hpp>


namespace {

// Pad::buttons bits and Pad::analog slots, in the SDK's order
enum : uint16_t { kUp = 1, kDown = 2, kLeft = 4, kRight = 8, kStart = 16, kBack = 32, kLeftThumb = 64, kRightThumb = 128 };
enum { kA, kB, kX, kY, kBlack, kWhite, kLeftTrigger, kRightTrigger };

bool Held(int vk) { return app::KeyHeld(vk); }

// Keyboard as a controller on port 1, while the game window has the focus:
// WASD or the arrows move, IJKL turn the camera, Enter Start, Backspace Back,
// Space A, Left Ctrl X, Left Shift B, E Y, Q and R the triggers, 1 and 2 white and black.
void Keyboard(input::Pad& pad) {
    if (!app::Focused()) return;
    auto stick = [](int neg, int neg2, int pos, int pos2) {
        int v = (Held(pos) || Held(pos2) ? 1 : 0) - (Held(neg) || Held(neg2) ? 1 : 0);
        return int16_t(v * 32767);
    };
    if (int16_t x = stick('A', VK_LEFT, 'D', VK_RIGHT)) pad.lx = x;
    if (int16_t y = stick('S', VK_DOWN, 'W', VK_UP)) pad.ly = y;
    if (int16_t x = stick('J', 'J', 'L', 'L')) pad.rx = x;
    if (int16_t y = stick('K', 'K', 'I', 'I')) pad.ry = y;
    if (Held(VK_RETURN)) pad.buttons |= kStart;
    if (Held(VK_BACK)) pad.buttons |= kBack;
    constexpr struct { int vk, slot; } kKeys[] = {{VK_SPACE, kA},  {VK_LSHIFT, kB}, {VK_LCONTROL, kX}, {'E', kY},
                                                  {'2', kBlack},   {'1', kWhite},   {'Q', kLeftTrigger}, {'R', kRightTrigger}};
    for (auto& k : kKeys)
        if (Held(k.vk)) pad.analog[k.slot] = 0xFF;
}

// Test input: ININJA_SCRIPT="22:start 26:a 30:a 34:up" holds each named button for 200 ms at that second
// after launch, so a run can be driven without anyone at the controller. "40-43:r" holds one from second 40 to 43.
struct Step {
    double at, until;
    std::string name;
};

const std::vector<Step>& Script() {
    static const std::vector<Step> steps = [] {
        std::vector<Step> out;
        const char* s = std::getenv("ININJA_SCRIPT");
        while (s && *s) {
            char* end = nullptr;
            double at = std::strtod(s, &end);
            double until = at + 0.2;
            if (end != s && *end == '-') {
                const char* from = end + 1;
                until = std::strtod(from, &end);
                if (end == from) break;
            }
            if (end == s || *end != ':') break;
            s = end + 1;
            const char* e = s;
            while (*e && *e != ' ') e++;
            out.push_back({at, until, std::string(s, e)});
            s = *e ? e + 1 : e;
        }
        return out;
    }();
    return steps;
}

void Scripted(input::Pad& pad) {
    static const auto start = std::chrono::steady_clock::now();
    double t = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    for (auto& s : Script()) {
        if (t < s.at || t > s.until) continue;
        if (s.name == "start") pad.buttons |= kStart;
        else if (s.name == "back") pad.buttons |= kBack;
        else if (s.name == "up") pad.buttons |= kUp;
        else if (s.name == "down") pad.buttons |= kDown;
        else if (s.name == "left") pad.buttons |= kLeft;
        else if (s.name == "right") pad.buttons |= kRight;
        else if (s.name == "a") pad.analog[kA] = 0xFF;
        else if (s.name == "b") pad.analog[kB] = 0xFF;
        else if (s.name == "x") pad.analog[kX] = 0xFF;
        else if (s.name == "y") pad.analog[kY] = 0xFF;
        else if (s.name == "l") pad.analog[kLeftTrigger] = 0xFF;
        else if (s.name == "r") pad.analog[kRightTrigger] = 0xFF;
        else if (s.name == "fwd") pad.ly = 32767;
        else if (s.name == "white") pad.analog[kWhite] = 0xFF;
        else if (s.name == "black") pad.analog[kBlack] = 0xFF;
        else if (s.name == "rup") pad.ry = 32767;
        else if (s.name == "rdown") pad.ry = -32767;
        else if (s.name == "rleft") pad.rx = -32767;
        else if (s.name == "rright") pad.rx = 32767;
        else if (s.name == "sback") pad.ly = -32767;
        else if (s.name == "sleft") pad.lx = -32767;
        else if (s.name == "sright") pad.lx = 32767;
    }
}

void PadHook(int port, input::Pad& pad) {
    if (port != 0) return;
    pad.connected = true;
    if (!Script().empty()) Scripted(pad);
    // the Recomp menu reads the controller itself; while it is open the game gets a neutral pad
    if (recomp_menu::Pad(pad.buttons, pad.analog[kA] > 0x40, pad.analog[kB] > 0x40)) {
        pad = input::Pad{};
        pad.connected = true;
        return;
    }
    Keyboard(pad);
    RecompRowsPad(pad.buttons, pad.analog[kA], pad.lx, pad.ly);
    const bool first = FirstPerson();
    if (first ? g_invert_first_person_x : g_invert_camera_x) pad.rx = int16_t(-1 - pad.rx);
    if (first ? g_invert_first_person_y : g_invert_camera_y) pad.ry = int16_t(-1 - pad.ry);
}

// A settings file from before the first person view had its own switches: they start as the camera's were,
// which is what that version did in both views.
void LoadMore(const void* table) {
    const toml::table& t = *static_cast<const toml::table*>(table);
    if (!t.contains("invert_first_person_x")) g_invert_first_person_x = g_invert_camera_x;
    if (!t.contains("invert_first_person_y")) g_invert_first_person_y = g_invert_camera_y;
}

}  // namespace

// what the runtime asks of the game; strings must be set, hooks may stay null
const app::GameInfo app::kGame = {
    .title = L"I-Ninja",                    // window and splash
    .short_title = L"I-Ninja",              // message boxes
    .name = L"ININJA",                      // window classes, crash dumps, handover event
    .log = "ininja",                        // log file prefix
    .settings = "settings.toml",            // settings file beside the exe
    .splash = L"splash",                    // optional splash.png or splash.bmp beside the exe
    .missing = L"Put the game in the assets folder: its disc image (.iso), or default.xbe with its folders beside it.",
    .images = {{"default.xbe", "ININJA"}},  // each recompiled xbe and its exe, for title launches
    .options = {{"skip_intro_videos", &g_skip_intro_videos, nullptr},
                {"invert_camera_x", &g_invert_camera_x, nullptr},
                {"invert_camera_y", &g_invert_camera_y, nullptr},
                {"invert_first_person_x", &g_invert_first_person_x, nullptr},
                {"invert_first_person_y", &g_invert_first_person_y, nullptr},
                {"show_fps", &g_show_fps, nullptr},
                {"frame_rate", nullptr, &g_frame_rate},
                {"language", nullptr, &g_language},
                {"aspect_ratio", nullptr, &g_aspect_ratio},
                {"cheat_big_heads", &g_cheat_big_heads, nullptr},
                {"cheat_infinite_rage", &g_cheat_infinite_rage, nullptr},
                {"cheat_infinite_ammo", &g_cheat_infinite_ammo, nullptr},
                {"cheat_infinite_continues", &g_cheat_infinite_continues, nullptr}},  // game settings kept in the settings file
    .load = LoadMore,                       // reads more from the settings file's toml::table
    .save = nullptr,                        // writes more into it
    .init = [] { recomp_opt::Apply(); },                     // after the settings load, before the window and boot
    .loaded = nullptr,                      // image in memory, before its entry point runs
    .window = [](void*) { recomp_opt::Apply(); },  // the game window is up
    .message = nullptr,                     // window messages first; true takes one
    .ui = [](double fps) { recomp_menu::Draw(fps, app::Focused()); },  // the Recomp menu
    .pad = PadHook,                         // keyboard and scripted test input on port 1
    .rumble = nullptr,                      // changes a rumble before it is set
    .storage = ImportSaves,                 // the hard drive folder is known, before boot
};

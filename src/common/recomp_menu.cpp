// The Recomp menu: the port's own options, drawn over the game. The game's Options screen is built by its
// own code and data in the level archives, so this is an overlay rather than an entry in that screen.
// Open and close: F1 on the keyboard, or Back + Start on the controller. D-pad or arrows move, A, Enter or
// left/right change the option, B or Escape close it.
#include <windows.h>

#include <atomic>
#include <cstdio>

#include "app/app.h"
#include "imgui.h"

#include "../game/port.h"

namespace recomp_menu {
namespace {

enum : uint32_t { kUp = 1, kDown = 2, kLeft = 4, kRight = 8, kAccept = 16, kClose = 32, kToggle = 64 };
constexpr uint16_t kPadUp = 1, kPadDown = 2, kPadLeft = 4, kPadRight = 8, kPadStart = 16, kPadBack = 32;

std::atomic<bool> g_open{false};
std::atomic<bool> g_swallow{false};   // closed with a button still down: the game gets nothing until it is up
std::atomic<uint32_t> g_pad_keys{0};  // the controller's menu keys as last polled
uint32_t g_held = 0;
int g_selected = 0;

uint32_t KeyboardKeys(bool focused) {
    if (!focused) return 0;
    auto down = [](int vk) { return (GetAsyncKeyState(vk) & 0x8000) != 0; };
    uint32_t k = 0;
    if (down(VK_F1)) k |= kToggle;
    if (!g_open) return k;
    if (down(VK_UP)) k |= kUp;
    if (down(VK_DOWN)) k |= kDown;
    if (down(VK_LEFT)) k |= kLeft;
    if (down(VK_RIGHT)) k |= kRight;
    if (down(VK_RETURN) || down(VK_SPACE)) k |= kAccept;
    if (down(VK_ESCAPE) || down(VK_BACK)) k |= kClose;
    return k;
}

void Close() {
    app::Save();
    g_swallow = true;
    g_open = false;
}

}  // namespace

bool Pad(uint16_t buttons, bool a, bool b) {
    uint32_t k = 0;
    if ((buttons & kPadBack) && (buttons & kPadStart)) k |= kToggle;
    if (buttons & kPadUp) k |= kUp;
    if (buttons & kPadDown) k |= kDown;
    if (buttons & kPadLeft) k |= kLeft;
    if (buttons & kPadRight) k |= kRight;
    if (a) k |= kAccept;
    if (b) k |= kClose;
    g_pad_keys = k;
    if (g_open || (k & kToggle)) return true;
    if (g_swallow) {
        if (buttons || a || b) return true;
        g_swallow = false;
    }
    return false;
}

void Draw(double fps, bool window_focused) {
    uint32_t keys = g_pad_keys | KeyboardKeys(window_focused);
    uint32_t pressed = keys & ~g_held;
    g_held = keys;

    ImGuiIO& io = ImGui::GetIO();
    float scale = io.DisplaySize.y / 540.0f;
    float w = io.DisplaySize.x, h = io.DisplaySize.y;
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    const ImU32 kWhite = IM_COL32(255, 255, 255, 255), kDim = IM_COL32(170, 170, 170, 255);
    const ImU32 kOff = IM_COL32(110, 110, 110, 255), kShadow = IM_COL32(0, 0, 0, 220);
    auto text = [&](float x, float y, float size, ImU32 color, const char* s, int align = 0) {
        float px = size * scale;
        float tw = ImGui::GetFont()->CalcTextSizeA(px, 10000.0f, 0.0f, s).x;
        if (align == 1) x -= tw * 0.5f;
        if (align == 2) x -= tw;
        dl->AddText(nullptr, px, ImVec2(x + scale, y + scale), kShadow, s);
        dl->AddText(nullptr, px, ImVec2(x, y), color, s);
    };

    if (g_show_fps) {
        char fps_text[32];
        std::snprintf(fps_text, sizeof fps_text, "%.0f FPS", fps);
        text(12 * scale, 8 * scale, 14, kWhite, fps_text);
    }

    if (pressed & kToggle) {
        if (g_open) Close();
        else {
            g_selected = 0;
            g_open = true;
        }
        return;
    }
    if (!g_open) return;
    if (pressed & kClose) {
        Close();
        return;
    }
    const int count = recomp_opt::Count();
    if (pressed & kUp) g_selected = (g_selected + count - 1) % count;
    if (pressed & kDown) g_selected = (g_selected + 1) % count;
    if (pressed & (kAccept | kLeft | kRight)) recomp_opt::Change(g_selected, (pressed & kLeft) ? -1 : (pressed & kRight) ? 1 : 0);

    dl->AddRectFilled(ImVec2(0, 0), ImVec2(w, h), IM_COL32(0, 0, 0, 170));
    text(w * 0.5f, h * 0.12f, 30, kWhite, "Recomp Options", 1);
    dl->AddLine(ImVec2(0, h * 0.225f), ImVec2(w, h * 0.225f), IM_COL32(255, 255, 255, 120), scale);
    float y = h * 0.27f, row = h * 0.075f;
    for (int i = 0; i < count; i++, y += row) {
        bool selected = i == g_selected;
        if (selected)
            dl->AddRectFilled(ImVec2(w * 0.06f, y - row * 0.15f), ImVec2(w * 0.94f, y + row * 0.65f), IM_COL32(255, 255, 255, 36));
        text(w * 0.09f, y, 20, selected ? kWhite : kDim, recomp_opt::Label(i));
        if (recomp_opt::IsToggle(i)) {
            bool on = recomp_opt::On(i);
            text(w * 0.68f, y, 20, on ? kWhite : kOff, "On");
            text(w * 0.80f, y, 20, on ? kOff : kWhite, "Off");
        } else {
            text(w * 0.68f, y, 20, kWhite, recomp_opt::Value(i));
        }
    }
    text(w * 0.09f, h * 0.75f, 15, kDim, recomp_opt::Help(g_selected));
    dl->AddLine(ImVec2(0, h * 0.84f), ImVec2(w, h * 0.84f), IM_COL32(255, 255, 255, 120), scale);
    text(w * 0.07f, h * 0.87f, 15, kWhite, "D-pad / arrows: select    A / Enter: change");
    text(w * 0.93f, h * 0.87f, 15, kWhite, "B / Esc: close", 2);
}

}  // namespace recomp_menu

// The Recomp menu: the port's own options, drawn over the game. The game's Options screen is built by its
// own code and data in the level archives, so this is an overlay rather than an entry in that screen.
// Open and close: F1 on the keyboard, or Back + Start on the controller. D-pad or arrows move, A, Enter or
// left/right change the option, B or Escape close it.
#include "core/host.h"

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
int g_page = 0;    // 0 the options, 1 the cheats
int g_selected = 0;  // the place in the page of the selected row
int g_first = 0;   // the first row shown: the list scrolls
int g_drop = -1;   // the entry lit in the selected row's open list, -1 while it is closed
constexpr int kRowsShown = 6;

uint32_t KeyboardKeys(bool focused) {
    if (!focused) return 0;
    auto down = [](int vk) { return app::KeyHeld(vk); };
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
            g_page = g_selected = g_first = 0;
            g_drop = -1;
            g_open = true;
        }
        return;
    }
    if (!g_open) return;
    int count = recomp_opt::Rows(g_page);
    int row = recomp_opt::Row(g_page, g_selected);
    int choices = recomp_opt::Choices(row);
    auto open = [&](int page) {
        g_page = page;
        g_selected = g_first = 0;
        count = recomp_opt::Rows(page);
        row = recomp_opt::Row(page, 0);
        choices = recomp_opt::Choices(row);
    };
    if (g_drop >= 0) {
        // the open list: up and down move in it, A takes the entry, B leaves the choice as it was
        if (pressed & kUp) g_drop = (g_drop + choices - 1) % choices;
        if (pressed & kDown) g_drop = (g_drop + 1) % choices;
        if (pressed & kAccept) recomp_opt::Choose(row, g_drop);
        if (pressed & (kAccept | kClose)) g_drop = -1;
    } else if ((pressed & kClose) && g_page) {
        open(0);  // from the cheats back to the options
    } else if (pressed & kClose) {
        Close();
        return;
    } else {
        if (pressed & kUp) g_selected = (g_selected + count - 1) % count;
        if (pressed & kDown) g_selected = (g_selected + 1) % count;
        row = recomp_opt::Row(g_page, g_selected);
        choices = recomp_opt::Choices(row);
        if (recomp_opt::Opens(row) >= 0) {
            if (pressed & kAccept) open(recomp_opt::Opens(row));
        } else if (choices && (pressed & kAccept)) g_drop = recomp_opt::Chosen(row);
        else if (pressed & (kAccept | kLeft | kRight))
            recomp_opt::Change(row, (pressed & kLeft) ? -1 : (pressed & kRight) ? 1 : 0);
    }
    if (g_selected < g_first) g_first = g_selected;
    if (g_selected >= g_first + kRowsShown) g_first = g_selected - kRowsShown + 1;

    dl->AddRectFilled(ImVec2(0, 0), ImVec2(w, h), IM_COL32(0, 0, 0, 170));
    text(w * 0.5f, h * 0.12f, 30, kWhite, g_page ? "Cheats" : "Recomp Options", 1);
    dl->AddLine(ImVec2(0, h * 0.225f), ImVec2(w, h * 0.225f), IM_COL32(255, 255, 255, 120), scale);
    float y = h * 0.27f, step = h * 0.075f;
    for (int n = g_first; n < count && n < g_first + kRowsShown; n++, y += step) {
        bool selected = n == g_selected;
        int i = recomp_opt::Row(g_page, n);
        if (selected)
            dl->AddRectFilled(ImVec2(w * 0.06f, y - step * 0.15f), ImVec2(w * 0.94f, y + step * 0.65f), IM_COL32(255, 255, 255, 36));
        text(w * 0.09f, y, 20, selected ? kWhite : kDim, recomp_opt::Label(i));
        if (recomp_opt::Opens(i) >= 0) {
            text(w * 0.91f, y, 20, selected ? kWhite : kDim, ">", 2);  // it opens a page
        } else if (recomp_opt::IsToggle(i)) {
            bool on = recomp_opt::On(i);
            text(w * 0.68f, y, 20, on ? kWhite : kOff, "On");
            text(w * 0.80f, y, 20, on ? kOff : kWhite, "Off");
        } else {
            text(w * 0.68f, y, 20, kWhite, recomp_opt::Value(i));
            if (recomp_opt::Choices(i)) text(w * 0.91f, y, 20, selected ? kWhite : kDim, "v", 2);  // it opens as a list
        }
    }
    // more rows above or below
    if (g_first > 0) text(w * 0.5f, h * 0.232f, 13, kDim, "^", 1);
    if (g_first + kRowsShown < count) text(w * 0.5f, h * 0.715f, 13, kDim, "v", 1);
    text(w * 0.09f, h * 0.75f, 15, kDim, recomp_opt::Help(row));
    dl->AddLine(ImVec2(0, h * 0.84f), ImVec2(w, h * 0.84f), IM_COL32(255, 255, 255, 120), scale);
    text(w * 0.07f, h * 0.87f, 15, kWhite,
         recomp_opt::Opens(row) >= 0 ? "D-pad / arrows: select    A / Enter: open" : "D-pad / arrows: select    A / Enter: change");
    text(w * 0.93f, h * 0.87f, 15, kWhite, g_drop >= 0 || g_page ? "B / Esc: back" : "B / Esc: close", 2);
    if (g_drop < 0) return;

    // the selected row's list, over the rows
    const float line = h * 0.058f, top = (h - line * choices) * 0.5f, left = w * 0.60f, right = w * 0.94f;
    dl->AddRectFilled(ImVec2(left, top - line * 0.3f), ImVec2(right, top + line * (choices + 0.3f)), IM_COL32(16, 18, 22, 255));
    dl->AddRect(ImVec2(left, top - line * 0.3f), ImVec2(right, top + line * (choices + 0.3f)), IM_COL32(255, 255, 255, 120), 0, 0, scale);
    const int chosen = recomp_opt::Chosen(row);
    for (int n = 0; n < choices; n++) {
        float ly = top + line * n;
        if (n == g_drop) dl->AddRectFilled(ImVec2(left, ly), ImVec2(right, ly + line), IM_COL32(255, 255, 255, 48));
        text(left + w * 0.04f, ly + line * 0.18f, 18, n == g_drop ? kWhite : kDim, recomp_opt::Choice(row, n));
        if (n == chosen) text(left + w * 0.012f, ly + line * 0.18f, 18, kWhite, "*");
    }
}

}  // namespace recomp_menu

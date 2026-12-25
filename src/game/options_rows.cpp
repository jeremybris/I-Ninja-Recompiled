// Recomp rows in the game's own Options screen. The screen is drawn by the game's script every frame through
// native text functions: set position, scale and colour, then draw a localized string. When the script draws
// its last row, "Reset Options", the port draws a "Recomp" group below it with the same functions, so the rows
// use the game's font and layout. The script knows nothing of them: moving down from Reset Options hands the
// selection to the port, which keeps the direction and A presses from the game until it moves back out.
// The group's first row, Cheats, opens the game's cheats in the group's place, under their own heading.
#include <atomic>
#include <chrono>
#include <cstring>

#include "app/app.h"
#include "kernel/memory.h"
#include "xdk/hle.h"

#include "port.h"

namespace {

// script natives, fn(strat, args), and the text state they set (x, y, ?, r, g, b, scale, ?)
constexpr uint32_t kSetPos = 0x3C3F0, kSetScale = 0x3C910, kSetColor = 0x3C920, kDrawText = 0x3C470, kNothing = 0x349E0;
constexpr uint32_t kTextState = 0x11D790;
constexpr uint32_t kBright = 0xA0, kDim = 0x50;
constexpr float kOnX = -75.0f, kOffX = -36.0f;  // where the script puts Vibration's On and Off

constexpr int kMaxRows = 24, kShown = 6;  // rows there are at most, and rows that fit: the list scrolls
constexpr float kRowStep = 17.0f;  // the game's rows are 20 apart: these are closer, to fit above the hint line

uint32_t g_args = 0, g_header[2] = {}, g_hint = 0, g_hint_open = 0, g_labels[kMaxRows] = {}, g_values[kMaxRows] = {};  // guest memory: an argument block, localized strings
uint32_t g_on = 0, g_off = 0;                                 // the game's own "On" and "Off"
float g_x = 0, g_y = 0;                                       // as the script last set them
uint32_t g_color = 0;

std::atomic<int64_t> g_seen{0};  // when Reset Options was last drawn
std::atomic<bool> g_reset_selected{false}, g_in{false};
std::atomic<int> g_sel{0};   // the place in the page of the selected row
std::atomic<int> g_page{0};  // 0 the options, 1 the cheats
std::atomic<int> g_top{0};   // the first row shown
bool g_swallow = false;
uint32_t g_prev = 0;

int64_t Now() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

// a localized string object: the text of each language from +4
uint32_t Localized(uint8_t* base, uint32_t& at, const char* text) {
    uint32_t str = at;
    std::strcpy((char*)base + str, text);
    at += (uint32_t(std::strlen(text)) + 4) & ~3u;
    uint32_t obj = at;
    for (int i = 0; i < 12; i++) *(uint32_t*)(base + obj + i * 4) = i ? str : 0;
    at += 48;
    return obj;
}

int RowCount() { return recomp_opt::Rows(g_page); }
int RowAt(int n) { return recomp_opt::Row(g_page, n); }

void Init(uint8_t* base) {
    uint32_t at = mem::AllocSystem(0x1000);
    std::memset(base + at, 0, 0x1000);
    g_args = at;
    at += 0x40;
    for (int page = 0; page < 2; page++) g_header[page] = Localized(base, at, recomp_opt::Title(page));
    g_hint = Localized(base, at, "Use \x0e to change option");  // 0E is the left stick picture
    g_hint_open = Localized(base, at, "Press \x01 to select");   // 01 is the A button picture
    for (int i = 0; i < recomp_opt::Count() && i < kMaxRows; i++) {
        g_labels[i] = Localized(base, at, recomp_opt::Label(i));
        if (!recomp_opt::IsToggle(i) && recomp_opt::Opens(i) < 0) g_values[i] = Localized(base, at, "0000000 x 0000000");  // room for any value
    }
}

void Native(X86Context& ctx, uint8_t* base, uint32_t strat, uint32_t fn, uint32_t a0, uint32_t a1 = 0, uint32_t a2 = 0) {
    uint32_t* a = (uint32_t*)(base + g_args);
    a[0] = a0, a[1] = a1, a[2] = a2;
    kernel::CallGuest(ctx, fn, {strat, g_args});
}

uint32_t Bits(float f) {
    uint32_t v;
    std::memcpy(&v, &f, 4);
    return v;
}

void Text(X86Context& ctx, uint8_t* base, uint32_t strat, uint32_t obj, float x, float y, bool big, uint32_t color) {
    Native(ctx, base, strat, kSetPos, Bits(x), Bits(y));
    Native(ctx, base, strat, kSetScale, Bits(big ? 1.0f : 0.8f));
    Native(ctx, base, strat, kSetColor, color, color, color);
    Native(ctx, base, strat, kDrawText, obj);
}

// the script is about to draw Reset Options, with its position, scale and colour set
void Draw(X86Context& ctx, uint8_t* base, uint32_t strat) {
    bool selected = g_color == kBright;
    g_reset_selected = selected;
    g_seen = Now();
    if (!g_on || !g_off) return;
    if (!g_args) Init(base);

    uint32_t state[8], eax = ctx.eax, ecx = ctx.ecx, edx = ctx.edx;
    std::memcpy(state, base + kTextState, sizeof state);
    bool in = g_in;
    int sel = g_sel;
    float x = g_x, reset_y = g_y + (selected ? 5.0f : 0.0f);  // a selected row is drawn larger and 5 higher
    float y = reset_y + 25.0f;  // a group heading is 25 below the row before it, its first row 25 below that
    Text(ctx, base, strat, g_header[g_page], x - 15.0f, y, true, kBright);
    y += 22.0f;
    // the rows shown follow the selection
    int top = g_top;
    if (!in) top = 0;
    else if (sel < top) top = sel;
    else if (sel >= top + kShown) top = sel - kShown + 1;
    g_top = top;
    for (int n = top; n < RowCount() && n < top + kShown; n++, y += kRowStep) {
        bool cur = in && sel == n;
        int i = RowAt(n);
        if (i >= kMaxRows) break;
        Text(ctx, base, strat, g_labels[i], x, cur ? y - 5.0f : y, cur, cur ? kBright : kDim);
        if (recomp_opt::Opens(i) >= 0) {  // a row that opens a page has no value
        } else if (recomp_opt::IsToggle(i)) {
            bool on = recomp_opt::On(i);
            Text(ctx, base, strat, g_on, kOnX, y, false, on ? kBright : kDim);
            Text(ctx, base, strat, g_off, kOffX, y, false, on ? kDim : kBright);
        } else {  // the value where On would be, its text written into the string the object points at
            const char* value = recomp_opt::Value(i);
            if (std::strlen(value) <= 17) std::strcpy((char*)base + *(uint32_t*)(base + g_values[i] + 4), value);
            Text(ctx, base, strat, g_values[i], kOnX, y, false, kBright);
        }
    }
    std::memcpy(base + kTextState, state, sizeof state);
    if (in) {  // the selection is on a Recomp row: Reset Options as an unselected row
        Native(ctx, base, strat, kSetPos, Bits(x), Bits(reset_y));
        Native(ctx, base, strat, kSetScale, Bits(0.8f));
        Native(ctx, base, strat, kSetColor, kDim, kDim, kDim);
    }
    ctx.eax = eax, ctx.ecx = ecx, ctx.edx = edx;
}

}  // namespace

bool RecompRowsShown() { return Now() - g_seen < 300; }

// before each native call of the script interpreter: ctx.eax is the function
void RecompRowsNative(X86Context& ctx, uint8_t* base, uint32_t strat, uint32_t args) {
    const uint32_t* a = (const uint32_t*)(base + args);
    switch (ctx.eax) {
        case kSetPos:
            std::memcpy(&g_x, &a[0], 4);
            std::memcpy(&g_y, &a[1], 4);
            return;
        case kSetColor:
            g_color = a[0];
            return;
        case kDrawText:
            break;
        default:
            return;
    }
    uint32_t obj = a[0];
    if (obj < 0x10000 || obj >= 0x8000000) return;
    uint32_t english = *(uint32_t*)(base + obj + 4);
    if (english < 0x10000 || english >= 0x8000000) return;
    const char* s = (const char*)base + english;
    if (!std::strcmp(s, "On")) g_on = obj;
    else if (!std::strcmp(s, "Off")) g_off = obj;
    else if (!std::strcmp(s, "Reset Options")) Draw(ctx, base, strat);
    else if (g_in && g_hint && !std::strncmp(s, "Press \x01 to reset", 16)) {  // its hint: the one for an On/Off row
        uint32_t ecx = ctx.ecx, edx = ctx.edx;
        Native(ctx, base, strat, kDrawText, recomp_opt::Opens(RowAt(g_sel)) >= 0 ? g_hint_open : g_hint);
        ctx.ecx = ecx, ctx.edx = edx;
        ctx.eax = kNothing;
    }
}

// the pad before the game reads it
void RecompRowsPad(uint16_t& buttons, uint8_t& a_button, int16_t& lx, int16_t& ly) {
    enum : uint32_t { kUp = 1, kDown = 2, kLeft = 4, kRight = 8, kA = 16 };
    if (Now() - g_seen > 200) {  // the Options screen is not up
        g_page = 0;
        g_in = false;
        g_swallow = false;
        g_prev = 0;
        return;
    }
    uint32_t keys = 0;
    if ((buttons & 1) || ly > 16000) keys |= kUp;
    if ((buttons & 2) || ly < -16000) keys |= kDown;
    if ((buttons & 4) || lx < -16000) keys |= kLeft;
    if ((buttons & 8) || lx > 16000) keys |= kRight;
    if (a_button > 0x40) keys |= kA;
    uint32_t pressed = keys & ~g_prev;
    g_prev = keys;
    auto clear = [&] {
        buttons &= ~0xF;
        lx = ly = 0;
        a_button = 0;
    };
    if (g_swallow) {  // left the rows upwards: that press is not the game's
        if (keys & (kUp | kDown)) {
            clear();
            return;
        }
        g_swallow = false;
    }
    if (!g_in) {
        if (g_reset_selected && (pressed & kDown)) {
            g_sel = 0;
            g_in = true;
            clear();
        }
        return;
    }
    int sel = g_sel;
    if (pressed & kUp) {
        if (sel == 0) {
            g_page = 0;
            g_in = false;
            g_swallow = true;
        } else g_sel = sel - 1;
    } else if (pressed & kDown) {
        if (sel == RowCount() - 1) {  // past the last row: the game wraps from Reset Options to its first row
            g_page = 0;
            g_in = false;
            return;
        }
        g_sel = sel + 1;
    } else if (int page = recomp_opt::Opens(RowAt(sel)); page >= 0) {
        if (pressed & kA) {  // the other page, from its first row
            g_page = page;
            g_sel = 0;
            g_top = 0;
        }
    } else if (pressed & (kLeft | kRight | kA)) {
        recomp_opt::Change(RowAt(sel), (pressed & kLeft) ? -1 : (pressed & kRight) ? 1 : 0);
    }
    clear();
}

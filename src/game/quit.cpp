// Quit Game in the pause menu closes the program. In the game it goes back to the title screen: after its
// "Quit current game and return to title screen?" prompt, the pause script asks for the level 9-99, the title
// screen. Seen from the script's native calls: the prompt's text is replaced when the prompt starts, and the level
// change that follows a Yes closes the window as its close button does.
#define NOMINMAX
#include <windows.h>

#include <cstring>

#include "app/app.h"
#include "kernel/memory.h"
#include "xdk/hle.h"

namespace {

// natives, fn(strat, args): starts a menu's question with its text, sets up its text every frame, changes level
constexpr uint32_t kStartPrompt = 0x3B200, kDrawPrompt = 0x3D500, kChangeLevel = 0x3C070;
constexpr char kPromptStart[] = "You will lose any progress made since you last saved the game. Quit";
constexpr char kPrompt[] = "You will lose any progress made since you last saved the game. Quit the game?";
constexpr char kTitleLevel[] = "9-99";

uint32_t g_text = 0;       // guest memory: the prompt's new text
ULONGLONG g_prompted = 0;  // when the prompt was last drawn

bool Readable(const uint8_t* base, uint32_t p, size_t size) {
    return p >= 0x10000 && p < 0x7FF0000 && !IsBadReadPtr(base + p, size);
}

// The prompt's localized string object (the text of each language from +4), given the new text.
bool Prompt(uint8_t* base, uint32_t object) {
    if (!Readable(base, object, 8)) return false;
    uint32_t* text = (uint32_t*)(base + object + 4);
    if (g_text && *text == g_text) return true;
    if (!Readable(base, *text, sizeof kPromptStart) || std::memcmp(base + *text, kPromptStart, sizeof kPromptStart - 1)) return false;
    if (!g_text) {
        g_text = mem::AllocSystem(sizeof kPrompt);
        std::memcpy(base + g_text, kPrompt, sizeof kPrompt);
    }
    *text = g_text;
    return true;
}

}  // namespace

void QuitNative(X86Context& ctx, uint8_t* base, uint32_t args) {
    if (ctx.eax != kStartPrompt && ctx.eax != kDrawPrompt && ctx.eax != kChangeLevel) return;
    if (!Readable(base, args, 12)) return;
    const uint32_t* a = (const uint32_t*)(base + args);
    if (ctx.eax == kStartPrompt) {
        Prompt(base, a[2]);  // before the prompt's script reads the text
    } else if (ctx.eax == kDrawPrompt) {
        if (Prompt(base, a[0])) g_prompted = GetTickCount64();
    } else if (g_prompted && GetTickCount64() - g_prompted < 5000 && Readable(base, a[1], sizeof kTitleLevel) &&
               !std::memcmp(base + a[1], kTitleLevel, sizeof kTitleLevel)) {
        PostMessageW((HWND)app::Window(), WM_CLOSE, 0, 0);
        Sleep(INFINITE);  // the game stops here; the window's thread ends the program
    }
}

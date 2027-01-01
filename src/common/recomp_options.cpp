// The Recomp options both menus show: the port's flags, the resolution and the frame rate, and on a page of
// their own the game's cheats.
#include "core/host.h"

#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#include "app/app.h"

#include "../game/port.h"

bool g_skip_intro_videos = true;
bool g_invert_camera_x = false;
bool g_invert_camera_y = false;
bool g_invert_first_person_x = false;
bool g_invert_first_person_y = false;
bool g_show_fps = false;
uint32_t g_frame_rate = 60;
uint32_t g_aspect_ratio = 0;
uint32_t g_language = kLanguageUnset;

namespace recomp_opt {
namespace {

struct Toggle {
    const char* label;
    const char* help;
    bool* flag;
};
const Toggle kToggles[] = {
    {"Invert X 3rd Person", "Reverses left and right on the right stick in the normal view.", &g_invert_camera_x},
    {"Invert Y 3rd Person", "Reverses up and down on the right stick in the normal view.", &g_invert_camera_y},
    {"Invert X 1st Person", "Reverses left and right on the right stick in the first person view.", &g_invert_first_person_x},
    {"Invert Y 1st Person", "Reverses up and down on the right stick in the first person view.", &g_invert_first_person_y},
    {"Skip Intro Videos", "Skips the logo movies when the game starts.", &g_skip_intro_videos},
    {"Show Frame Rate", "Shows the frame rate in the top left corner.", &g_show_fps},
    {"HDR", "HDR output with brighter highlights. Needs HDR switched on in Windows and the Direct3D 12 renderer.", &app::Get().hdr},
};
constexpr int kToggleCount = int(sizeof(kToggles) / sizeof(kToggles[0]));
constexpr int kResolution = kToggleCount, kAspect = kToggleCount + 1, kFrameRate = kToggleCount + 2;
constexpr int kAntiAlias = kToggleCount + 3, kAniso = kToggleCount + 4, kLanguage = kToggleCount + 5;
// the row that opens the Cheats page, that page's rows, one a cheat, and its row back
constexpr int kCheats = kToggleCount + 6, kFirstCheat = kCheats + 1;
int Back() { return kFirstCheat + cheats::Count(); }
bool IsCheat(int i) { return i >= kFirstCheat && i < Back(); }

// The ten languages with the most speakers. The console had a language setting that a game read when it started;
// console is that setting's value for the language, 0 where the console had none, and the game is started with it.
// The USA disc has English text alone (docs/EDITING.md, Language), so for now every other choice is a placeholder
// that plays in English.
struct Language {
    const char* name;
    const char* tag;   // how a system's language tag starts
    uint32_t console;
};
const Language kLanguages[] = {{"English", "en", 1}, {"Mandarin Chinese", "zh", 8}, {"Hindi", "hi", 0}, {"Spanish", "es", 5},
                               {"French", "fr", 4},  {"Arabic", "ar", 0},           {"Bengali", "bn", 0}, {"Portuguese", "pt", 9},
                               {"Russian", "ru", 0}, {"Urdu", "ur", 0}};
constexpr uint32_t kLanguageCount = sizeof(kLanguages) / sizeof(kLanguages[0]);

// the language the player's system is set to, English when it is none of the list
uint32_t SystemLanguage() {
    std::string tag = app::SystemLanguage();
    for (uint32_t i = 0; i < kLanguageCount; i++) {
        const char* own = kLanguages[i].tag;
        bool starts = tag.size() >= 2 && std::tolower(uint8_t(tag[0])) == own[0] && std::tolower(uint8_t(tag[1])) == own[1];
        if (starts && (tag.size() == 2 || !std::isalpha(uint8_t(tag[2])))) return i;
    }
    return 0;
}

// supersampling: the game is drawn with that many times the pixels (render_percent each way) and scaled down
struct Level {
    const char* name;
    uint32_t value;
};
const Level kAntiAliasLevels[] = {{"Off", 100}, {"2x", 141}, {"4x", 200}};
const Level kAnisoLevels[] = {{"Off", 0}, {"2x", 2}, {"4x", 4}, {"8x", 8}, {"16x", 16}};

// the level whose value is nearest the setting's
template <size_t N>
int LevelOf(const Level (&levels)[N], uint32_t value) {
    int at = 0;
    for (int i = 0; i < int(N); i++)
        if (value >= (levels[i].value + (i ? levels[i - 1].value : levels[i].value) + 1) / 2) at = i;
    return at;
}
template <size_t N>
uint32_t StepLevel(const Level (&levels)[N], uint32_t value, int dir) {
    int n = int(N), at = LevelOf(levels, value);
    at = dir < 0 ? (at > 0 ? at - 1 : 0) : dir > 0 ? (at < n - 1 ? at + 1 : n - 1) : (at + 1) % n;
    return levels[at].value;
}

struct Shape {
    const char* name;
    float aspect;
};
const Shape kShapes[] = {{"Auto", 0}, {"4:3", 4.0f / 3.0f}, {"16:10", 1.6f}, {"16:9", 16.0f / 9.0f}, {"21:9", 21.5f / 9.0f},
                         {"32:9", 32.0f / 9.0f}};
constexpr uint32_t kShapeCount = sizeof(kShapes) / sizeof(kShapes[0]);

// the refresh rate of the game window's monitor, read again each second; 0 when unreadable
uint32_t RefreshRate() {
    static uint32_t rate = 0;
    static ULONGLONG next = 0;
    if (ULONGLONG now = GetTickCount64(); now >= next) {
        next = now + 1000;
        rate = app::RefreshRate();
    }
    return rate;
}

// the most frames a second the display takes: with vsync each one waits for a refresh
uint32_t MostFrames() {
    uint32_t refresh = RefreshRate();
    return app::Get().vsync && refresh ? refresh : 1000;
}

// 30 and 60 always, the higher ones as far as the display goes, and its own refresh rate
std::vector<uint32_t> FrameRates() {
    std::vector<uint32_t> out{30, 60};
    uint32_t most = MostFrames(), refresh = RefreshRate();
    for (uint32_t r : {75u, 90u, 120u, 144u, 165u, 240u}) {
        if (refresh > 60 && refresh < r && refresh > out.back()) out.push_back(refresh);
        if (r <= most) out.push_back(r);
    }
    if (refresh > 240) out.push_back(refresh);
    return out;
}

// the desktop's own size first (0 x 0 in the settings), then smaller ones of the same shape
std::vector<app::Mode> Resolutions() {
    app::Mode desk = app::Desktop();
    std::vector<app::Mode> out{{0, 0}};
    for (uint32_t h : {480u, 600u, 720u, 900u, 1080u, 1200u, 1440u, 1600u, 2160u}) {
        if (h >= desk.height) break;
        uint32_t w = uint32_t(uint64_t(h) * desk.width / desk.height + 1) & ~1u;
        out.push_back({w, h});
    }
    return out;
}

template <typename T, typename Same>
void Step(const std::vector<T>& list, int dir, T& value, Same same) {
    int n = int(list.size()), at = 0;
    for (int i = 0; i < n; i++)
        if (same(list[i])) at = i;
    if (dir < 0) at = at > 0 ? at - 1 : 0;
    else if (dir > 0) at = at < n - 1 ? at + 1 : n - 1;
    else at = (at + 1) % n;  // the A button goes round
    value = list[at];
}

}  // namespace

int Count() { return Back() + 1; }

int Rows(int page) { return page == 1 ? cheats::Count() + 1 : kCheats + 1; }
int Row(int page, int n) {
    if (page == 1) return kFirstCheat + n;  // the cheats, then Back
    return n == 0 ? kCheats : n - 1;        // Cheats first, then the options
}
const char* Title(int page) { return page == 1 ? "Cheats" : "Recomp"; }
int Opens(int i) { return i == kCheats ? 1 : i == Back() ? 0 : -1; }

const char* Label(int i) {
    if (i < kToggleCount) return kToggles[i].label;
    if (i == kCheats) return "Cheats";
    if (IsCheat(i)) return cheats::Label(i - kFirstCheat);
    if (i == Back()) return "Back";
    if (i == kAntiAlias) return "Anti-Aliasing";
    if (i == kAniso) return "Anisotropic Filter";
    if (i == kLanguage) return "Language";
    return i == kResolution ? "Resolution" : i == kAspect ? "Aspect Ratio" : "Frame Rate";
}

const char* Help(int i) {
    if (i < kToggleCount) return kToggles[i].help;
    if (i == kCheats) return "The game's cheats as switches, with no button codes to enter. All are off until you turn them on.";
    if (IsCheat(i)) return cheats::Help(i - kFirstCheat);
    if (i == Back()) return "Back to the Recomp options.";
    if (i == kResolution) return "The size the game is drawn at.";
    if (i == kAntiAlias) return "Smooths edges by drawing the game with 2 or 4 times the pixels and scaling it down.";
    if (i == kAniso) return "Keeps textures sharp on surfaces seen at an angle. Off leaves the game's own filtering.";
    if (i == kLanguage) return "The game's language. This disc has English text only, so the other languages play in English for now.";
    if (i == kAspect) return "The shape of the picture. Auto fills the display; a wider shape shows more to the sides.";
    return "Frames per second. Above 60, in-between frames are drawn from the game's 60 steps a second.";
}

bool IsToggle(int i) { return i < kToggleCount || IsCheat(i); }
bool On(int i) { return IsCheat(i) ? cheats::On(i - kFirstCheat) : *kToggles[i].flag; }

const char* Value(int i) {
    static char text[2][32];
    if (Opens(i) >= 0) return "";
    if (i == kResolution) {
        app::Mode out = app::Output();
        std::snprintf(text[0], sizeof text[0], "%u x %u", out.width, out.height);
        return text[0];
    }
    if (i == kAntiAlias) return kAntiAliasLevels[LevelOf(kAntiAliasLevels, app::Get().render_percent)].name;
    if (i == kAniso) return kAnisoLevels[LevelOf(kAnisoLevels, app::Get().aniso)].name;
    if (i == kLanguage) return kLanguages[g_language < kLanguageCount ? g_language : 0].name;
    if (i == kAspect) return kShapes[g_aspect_ratio < kShapeCount ? g_aspect_ratio : 0].name;
    std::snprintf(text[1], sizeof text[1], "%u", FrameRate());
    return text[1];
}

uint32_t FrameRate() {
    uint32_t most = MostFrames();
    uint32_t rate = g_frame_rate < 20 ? 60 : g_frame_rate;
    return rate > most ? most : rate;
}

// The first start takes the system's language, and keeps it as the choice: later starts leave the choice alone.
void ChooseLanguage() {
    if (g_language < kLanguageCount) return;
    g_language = SystemLanguage();
    app::Save();
}

void Apply() {
    ChooseLanguage();
    // ININJA_CONSOLE_LANGUAGE=3 starts the game with that console language whatever the choice, to test with
    static const uint32_t started_with = [] {
        const char* test = std::getenv("ININJA_CONSOLE_LANGUAGE");
        return test ? uint32_t(std::atoi(test)) : kLanguages[g_language].console;  // the game reads it once, as it starts
    }();
    app::g_console_language = started_with ? started_with : 1;
    // Auto is the shape of what the game is shown on, no narrower than 4:3
    float aspect = kShapes[g_aspect_ratio < kShapeCount ? g_aspect_ratio : 0].aspect;
    if (aspect <= 0) {
        app::Mode out = app::Output();
        aspect = out.height ? float(out.width) / out.height : 16.0f / 9.0f;
        if (aspect < 4.0f / 3.0f) aspect = 4.0f / 3.0f;
    }
    app::Get().aspect = aspect;
    uint32_t rate = FrameRate();
    app::Get().fps_cap = rate > 60 ? 60 : rate;  // above 60 the game loop's hook paces the in-between frames
}

int Choices(int i) { return i == kLanguage ? int(kLanguageCount) : 0; }
const char* Choice(int, int n) { return kLanguages[n].name; }
int Chosen(int) { return int(g_language < kLanguageCount ? g_language : 0); }
void Choose(int i, int n) {
    if (i != kLanguage || n < 0 || n >= int(kLanguageCount)) return;
    g_language = uint32_t(n);
    app::Save();
}

void Change(int i, int dir) {
    if (Opens(i) >= 0) return;  // the menus open its page
    if (IsCheat(i)) {
        cheats::Change(i - kFirstCheat, dir);
    } else if (i < kToggleCount) {
        bool& flag = *kToggles[i].flag;
        flag = dir < 0 ? true : dir > 0 ? false : !flag;  // On is the left column, as in the game
    } else if (i == kResolution) {
        app::Settings& s = app::Get();
        app::Mode mode{s.width, s.height};
        Step(Resolutions(), dir, mode, [&](const app::Mode& m) { return m.width == s.width && m.height == s.height; });
        s.width = mode.width;
        s.height = mode.height;
        app::ApplyDisplay();
        Apply();
    } else if (i == kAntiAlias) {
        app::Get().render_percent = StepLevel(kAntiAliasLevels, app::Get().render_percent, dir);
    } else if (i == kAniso) {
        app::Get().aniso = StepLevel(kAnisoLevels, app::Get().aniso, dir);
    } else if (i == kLanguage) {
        int n = int(kLanguageCount), at = int(g_language < kLanguageCount ? g_language : 0);
        at = dir < 0 ? (at > 0 ? at - 1 : 0) : dir > 0 ? (at < n - 1 ? at + 1 : n - 1) : (at + 1) % n;
        g_language = uint32_t(at);
    } else if (i == kAspect) {
        int n = int(kShapeCount), at = int(g_aspect_ratio < kShapeCount ? g_aspect_ratio : 0);
        at = dir < 0 ? (at > 0 ? at - 1 : 0) : dir > 0 ? (at < n - 1 ? at + 1 : n - 1) : (at + 1) % n;
        g_aspect_ratio = uint32_t(at);
        Apply();
    } else {
        uint32_t rate = FrameRate();
        Step(FrameRates(), dir, rate, [&](uint32_t r) { return r == rate; });
        g_frame_rate = rate;
        Apply();
    }
    app::Save();
}

}  // namespace recomp_opt

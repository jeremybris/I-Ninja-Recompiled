// The host on Linux: the window, its events and the keyboard through SDL, a crash report in the log; the game is
// described by app::kGame. What main.cpp, splash.cpp and handover.cpp are on Windows.
#include <SDL3/SDL.h>
#include <SDL3/SDL_vulkan.h>

#include <signal.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <climits>
#include <cstring>
#include <fstream>
#include <thread>

#include <imgui.h>

#include "app/app.h"
#include "core/host.h"
#include "core/input.h"
#include "core/log.h"
#include "gpu/backend.h"
#include "image_symbols.h"
#include "kernel/kernel.h"

namespace input {
void Event(const SDL_Event& e);  // core/input.cpp: a controller plugged in or out
}

namespace app {

namespace {

SDL_Window* g_window = nullptr;
std::vector<std::string> g_args;
std::atomic<uint32_t> g_client_w{0}, g_client_h{0};
std::atomic<bool> g_focused{false};
uint32_t g_apply_event = 0, g_open_event = 0;  // SDL user events, from any thread to the window's

// the guest's registers and return addresses go to the log, then the signal takes its course
void Crashed(int sig, siginfo_t* info, void*) {
    static std::atomic<bool> once{false};
    if (!once.exchange(true)) {
        kernel::Thread* t = kernel::Current();
        uint64_t va = uint64_t(reinterpret_cast<uintptr_t>(info ? info->si_addr : nullptr));
        uint64_t base = uint64_t(reinterpret_cast<uintptr_t>(kernel::g_base));
        LOGE("signal %d (%s) on guest thread %X, address %llX, guest %08llX", sig, strsignal(sig), t ? t->id : 0,
             (unsigned long long)va, (unsigned long long)(va - base));
        if (t && t->ctx) kernel::LogGuestStack(*t->ctx, 256);
        logx::Flush();
    }
    signal(sig, SIG_DFL);
    raise(sig);
}

void DumpThreads() {
    gpu::g_capture = true;
    for (auto& t : kernel::Threads())
        if (t->ctx) {
            LOGI("thread %X", t->id);
            kernel::LogGuestStack(*t->ctx, 32);
        }
}

void ReadClientSize() {
    int w = 0, h = 0;
    bool hidden = (SDL_GetWindowFlags(g_window) & SDL_WINDOW_MINIMIZED) != 0;
    if (!hidden) SDL_GetWindowSizeInPixels(g_window, &w, &h);
    g_client_w = uint32_t(std::max(w, 0));
    g_client_h = uint32_t(std::max(h, 0));
}

// window thread only
void ApplyNow() {
    const Settings& s = Get();
    Mode out = Output();
    if (s.display_mode == DisplayMode::Windowed) {
        SDL_SetWindowFullscreen(g_window, false);
        SDL_SetWindowBordered(g_window, true);
        SDL_SetWindowSize(g_window, int(out.width), int(out.height));
        SDL_SetWindowPosition(g_window, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED);
    } else {
        // borderless covers the desktop as it is; fullscreen at another size asks the display for that mode
        SDL_DisplayMode mode{};
        SDL_DisplayID display = SDL_GetDisplayForWindow(g_window);
        bool exclusive = s.display_mode == DisplayMode::Fullscreen && s.width && s.height &&
                         SDL_GetClosestFullscreenDisplayMode(display, int(s.width), int(s.height), 0.0f, true, &mode);
        SDL_SetWindowFullscreenMode(g_window, exclusive ? &mode : nullptr);
        SDL_SetWindowFullscreen(g_window, true);
    }
    SDL_SyncWindow(g_window);
    ReadClientSize();
}

void Post(uint32_t type, int code = 0) {
    SDL_Event e{};
    e.type = type;
    e.user.code = code;
    SDL_PushEvent(&e);
}

// the Windows virtual key codes the game's code asks by
SDL_Scancode Scancode(int vk) {
    if (vk >= 'A' && vk <= 'Z') return SDL_Scancode(SDL_SCANCODE_A + (vk - 'A'));
    if (vk >= '1' && vk <= '9') return SDL_Scancode(SDL_SCANCODE_1 + (vk - '1'));
    if (vk >= 0x70 && vk <= 0x7B) return SDL_Scancode(SDL_SCANCODE_F1 + (vk - 0x70));
    switch (vk) {
        case '0': return SDL_SCANCODE_0;
        case 0x08: return SDL_SCANCODE_BACKSPACE;
        case 0x09: return SDL_SCANCODE_TAB;
        case 0x0D: return SDL_SCANCODE_RETURN;
        case 0x1B: return SDL_SCANCODE_ESCAPE;
        case 0x20: return SDL_SCANCODE_SPACE;
        case 0x25: return SDL_SCANCODE_LEFT;
        case 0x26: return SDL_SCANCODE_UP;
        case 0x27: return SDL_SCANCODE_RIGHT;
        case 0x28: return SDL_SCANCODE_DOWN;
        case 0x10: case 0xA0: return SDL_SCANCODE_LSHIFT;
        case 0xA1: return SDL_SCANCODE_RSHIFT;
        case 0x11: case 0xA2: return SDL_SCANCODE_LCTRL;
        case 0xA3: return SDL_SCANCODE_RCTRL;
        case 0x12: case 0xA4: return SDL_SCANCODE_LALT;
        case 0xA5: return SDL_SCANCODE_RALT;
        default: return SDL_SCANCODE_UNKNOWN;
    }
}

}  // namespace

void SetArguments(int argc, char** argv) { g_args.assign(argv, argv + argc); }
const std::vector<std::string>& Arguments() { return g_args; }

std::filesystem::path ExeDir() {
    static const std::filesystem::path dir = [] {
        char path[PATH_MAX] = {};
        ssize_t n = readlink("/proc/self/exe", path, sizeof(path) - 1);
        return n > 0 ? std::filesystem::path(std::string(path, size_t(n))).parent_path() : std::filesystem::current_path();
    }();
    return dir;
}

bool DataDirGiven() {
    const char* given = std::getenv("RECOMPLAUNCHER_DATA");
    return given && *given;
}

std::filesystem::path DataDir() {
    static const std::filesystem::path dir = [] {
        if (!DataDirGiven()) return ExeDir();
        std::filesystem::path given = std::getenv("RECOMPLAUNCHER_DATA");
        std::error_code ec;
        std::filesystem::create_directories(given, ec);
        return given;
    }();
    return dir;
}

std::wstring Argument(const wchar_t* name) {
    std::string flag = "--" + Utf8(name), value;
    for (size_t i = 1; i < g_args.size(); i++) {
        const std::string& a = g_args[i];
        if (a == flag && i + 1 < g_args.size()) value = g_args[i + 1];
        else if (a.rfind(flag + "=", 0) == 0) value = a.substr(flag.size() + 1);
    }
    return std::filesystem::path(value).wstring();
}

bool PrepareOnly() {
    static const bool prepare = std::find(g_args.begin(), g_args.end(), "--prepare") != g_args.end();
    return prepare;
}

std::string Utf8(const std::wstring& text) { return std::filesystem::path(text).string(); }

void PrepareLine(const std::string& line) {
    std::fputs((line + "\n").c_str(), stdout);
    std::fflush(stdout);
}

int Instance() {
    static const int n = std::clamp(std::atoi(Utf8(Argument(L"instance")).c_str()), 0, 8);
    return n;
}

bool MessageBox(const std::wstring& text, bool ask) {
    std::string message = Utf8(text), title = Utf8(kGame.short_title);
    std::fprintf(stderr, "%s: %s\n", title.c_str(), message.c_str());
    if (!SDL_WasInit(SDL_INIT_VIDEO) && !SDL_InitSubSystem(SDL_INIT_VIDEO)) return false;
    if (!ask) {
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, title.c_str(), message.c_str(), nullptr);
        return false;
    }
    const SDL_MessageBoxButtonData buttons[] = {{SDL_MESSAGEBOX_BUTTON_RETURNKEY_DEFAULT | SDL_MESSAGEBOX_BUTTON_ESCAPEKEY_DEFAULT, 0, "No"},
                                                {0, 1, "Yes"}};
    SDL_MessageBoxData box{SDL_MESSAGEBOX_WARNING, nullptr, title.c_str(), message.c_str(), 2, buttons, nullptr};
    int pressed = 0;
    return SDL_ShowMessageBox(&box, &pressed) && pressed == 1;
}

void* Window() { return g_window; }
Mode ClientSize() { return {g_client_w, g_client_h}; }
bool Focused() { return g_focused; }

bool KeyHeld(int vk) {
    SDL_Scancode code = Scancode(vk);
    int count = 0;
    const bool* keys = SDL_GetKeyboardState(&count);
    return keys && code != SDL_SCANCODE_UNKNOWN && int(code) < count && keys[code];
}

// ImGui's platform side: the frame's size and time, and the mouse as the window's events left it. The overlay is
// driven by app::KeyHeld and the controller, so no keys go to ImGui.
std::atomic<float> g_mouse_x{-1}, g_mouse_y{-1};
std::atomic<uint32_t> g_mouse_buttons{0};

void UiNewFrame() {
    ImGuiIO& io = ImGui::GetIO();
    Mode size = ClientSize();
    io.DisplaySize = ImVec2(float(size.width), float(size.height));
    static auto last = std::chrono::steady_clock::now();
    auto now = std::chrono::steady_clock::now();
    io.DeltaTime = std::max(std::chrono::duration<float>(now - last).count(), 1.0f / 1000.0f);
    last = now;
    io.AddMousePosEvent(g_mouse_x, g_mouse_y);
    uint32_t buttons = g_mouse_buttons;
    io.AddMouseButtonEvent(0, (buttons & SDL_BUTTON_LMASK) != 0);
    io.AddMouseButtonEvent(1, (buttons & SDL_BUTTON_RMASK) != 0);
}

void UiMouse(const SDL_Event& e) {
    if (e.type == SDL_EVENT_MOUSE_MOTION) {
        float scale = g_window ? SDL_GetWindowPixelDensity(g_window) : 1.0f;
        g_mouse_x = e.motion.x * scale;
        g_mouse_y = e.motion.y * scale;
    } else if (e.type == SDL_EVENT_MOUSE_BUTTON_DOWN || e.type == SDL_EVENT_MOUSE_BUTTON_UP) {
        g_mouse_buttons = SDL_GetMouseState(nullptr, nullptr);
    } else if (e.type == SDL_EVENT_WINDOW_MOUSE_LEAVE) {
        g_mouse_x = g_mouse_y = -1;
    }
}

std::vector<const char*> VulkanSurfaceExtensions() {
    uint32_t count = 0;
    const char* const* names = SDL_Vulkan_GetInstanceExtensions(&count);
    return names ? std::vector<const char*>(names, names + count) : std::vector<const char*>();
}

bool CreateVulkanSurface(void* instance, void* surface) {
    if (SDL_Vulkan_CreateSurface(g_window, static_cast<VkInstance>(instance), nullptr, static_cast<VkSurfaceKHR*>(surface)))
        return true;
    LOGE("window: %s", SDL_GetError());
    return false;
}

Mode Desktop() {
    SDL_DisplayID display = g_window ? SDL_GetDisplayForWindow(g_window) : SDL_GetPrimaryDisplay();
    if (const SDL_DisplayMode* mode = SDL_GetDesktopDisplayMode(display))
        return {uint32_t(mode->w * mode->pixel_density), uint32_t(mode->h * mode->pixel_density)};
    return {1280, 720};
}

uintptr_t DisplayId() { return g_window ? SDL_GetDisplayForWindow(g_window) : 0; }

std::string SystemLanguage() {
    // as gettext picks the language of messages; "C" and "POSIX" name none
    for (const char* name : {"LANGUAGE", "LC_ALL", "LC_MESSAGES", "LANG"}) {
        const char* value = std::getenv(name);
        if (!value || !*value) continue;
        std::string tag(value, std::strcspn(value, ":.@"));  // the first of a list, without its encoding
        if (tag != "C" && tag != "POSIX") return tag;
    }
    return {};
}

uint32_t RefreshRate() {
    const SDL_DisplayMode* mode = g_window ? SDL_GetCurrentDisplayMode(SDL_GetDisplayForWindow(g_window)) : nullptr;
    return mode && mode->refresh_rate > 1 ? uint32_t(mode->refresh_rate + 0.5f) : 0;
}

std::recursive_mutex& UiLock() {
    static std::recursive_mutex m;
    return m;
}

void ApplyDisplay() { Post(g_apply_event); }
void Quit() { Post(SDL_EVENT_QUIT); }

// no splash and no second process to hand over to: the window is up from the start
bool OpenSplash() { return false; }
void SplashFirstFrame() {}
void CloseSplash() {}
void OpenGameWindow(bool apply) { Post(g_open_event, apply); }
bool StartHandover() { return false; }
bool HandingOver() { return false; }
void FinishHandover() {}

namespace {

// read again each second: a mode change, a move to another display
uint32_t CachedRefreshRate() {
    static std::atomic<uint32_t> rate{0};
    static std::atomic<uint64_t> next{0};
    if (uint64_t now = GetTickCount64(); now >= next) {
        next = now + 1000;
        rate = app::RefreshRate();
    }
    return rate;
}

}  // namespace

void Pace() {
    using clock = std::chrono::steady_clock;
    static clock::time_point next = clock::now();
    uint32_t cap = Get().fps_cap;
    if (cap == kFpsCapRefresh) cap = CachedRefreshRate();
    auto now = clock::now();
    if (!cap) {
        next = now;
        return;
    }
    auto period = std::chrono::nanoseconds(1000000000ull / cap);
    next += period;
    if (next < now - period) next = now;
    if (auto ahead = next - clock::now(); ahead > std::chrono::milliseconds(1))
        std::this_thread::sleep_for(ahead - std::chrono::milliseconds(1));
    while (clock::now() < next) std::this_thread::yield();
}

}  // namespace app

int main(int argc, char** argv) {
    app::SetArguments(argc, argv);
    struct sigaction crash {};
    crash.sa_sigaction = app::Crashed;
    crash.sa_flags = SA_SIGINFO | SA_ONSTACK;
    for (int sig : {SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGABRT}) sigaction(sig, &crash, nullptr);
    signal(SIGPIPE, SIG_IGN);

    const auto& args = app::Arguments();
    bool relaunched = std::find(args.begin(), args.end(), "--relaunched") != args.end();
    std::string log = app::kGame.log;
    if (app::Instance() > 1) log += "-" + std::to_string(app::Instance());
    logx::Init((app::DataDir() / "logs").string(), log, relaunched);
    app::Load();
    if (app::kGame.init) app::kGame.init();
    if (relaunched && !logx::kVerbose) LOGR("Relaunched: %s", IMAGE_XBE);
    else app::LogSystem();

    app::GameFiles game;
    if (!app::FindGame(game)) return 1;
    if (!app::PrepareGameCode(game)) return 1;
    if (app::PrepareOnly()) return 0;

    SDL_SetAppMetadata(app::Utf8(app::kGame.title).c_str(), nullptr, nullptr);
    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMEPAD)) {
        LOGE("window: SDL failed to start: %s", SDL_GetError());
        return 1;
    }
    app::g_apply_event = SDL_RegisterEvents(2);
    app::g_open_event = app::g_apply_event + 1;
    std::string title = app::Utf8(app::kGame.title);
    if (app::Instance()) title += " [" + std::to_string(app::Instance()) + "]";
    app::g_window = SDL_CreateWindow(title.c_str(), 1280, 720,
                                     SDL_WINDOW_VULKAN | SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY | SDL_WINDOW_HIDDEN);
    if (!app::g_window) {
        LOGE("window: %s", SDL_GetError());
        app::MessageBox(L"The game's window could not be opened: the Vulkan library was not found.");
        return 1;
    }
    app::ApplyNow();
    SDL_ShowWindow(app::g_window);
    SDL_RaiseWindow(app::g_window);
    SDL_SyncWindow(app::g_window);
    app::ReadClientSize();
    app::g_focused = (SDL_GetWindowFlags(app::g_window) & SDL_WINDOW_INPUT_FOCUS) != 0;

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard | ImGuiConfigFlags_NavEnableGamepad;

    input::Init();
    if (app::kGame.window) app::kGame.window(app::g_window);
    std::string hdd = app::Instance() > 1 ? "hdd" + std::to_string(app::Instance()) : "hdd";
    // in a launcher's data folder when one is given; else hdd_path.txt beside the exe names another folder for the
    // console's hard drive (the saves), relative to the exe
    std::filesystem::path hdd_dir = app::ExeDir() / hdd;
    if (app::DataDirGiven()) {
        hdd_dir = app::DataDir() / hdd;
    } else if (std::ifstream named(app::ExeDir() / "hdd_path.txt"); named && !app::Instance()) {
        std::string line;
        std::getline(named, line);
        while (!line.empty() && (line.back() == char(13) || line.back() == ' ')) line.pop_back();
        if (!line.empty()) hdd_dir = (app::ExeDir() / std::filesystem::path(line)).lexically_normal();
    }
    if (app::kGame.storage && !app::Instance()) app::kGame.storage(hdd_dir.wstring().c_str());
    if (!kernel::Boot(std::move(game.xbe), IMAGE_XBE, game.dir.string(), hdd_dir.string())) {
        app::MessageBox(L"The game failed to start, see the log in the logs folder.");
        return 1;
    }

    SDL_Event e;
    while (SDL_WaitEvent(&e)) {
        if (e.type == SDL_EVENT_QUIT) break;
        {
            std::lock_guard lock(app::UiLock());
            app::UiMouse(e);
        }
        if (e.type == app::g_apply_event) {
            app::ApplyNow();
        } else if (e.type == app::g_open_event) {
            if (e.user.code) app::ApplyNow();
            SDL_ShowWindow(app::g_window);
            SDL_RaiseWindow(app::g_window);
        } else if (e.type == SDL_EVENT_KEY_DOWN) {
            if (e.key.scancode == SDL_SCANCODE_F3 && !e.key.repeat) app::DumpThreads();
        } else if (e.type == SDL_EVENT_WINDOW_FOCUS_GAINED || e.type == SDL_EVENT_WINDOW_FOCUS_LOST) {
            app::g_focused = e.type == SDL_EVENT_WINDOW_FOCUS_GAINED;
        } else if (e.type == SDL_EVENT_GAMEPAD_ADDED || e.type == SDL_EVENT_GAMEPAD_REMOVED) {
            input::Event(e);
        } else if (e.type >= SDL_EVENT_WINDOW_FIRST && e.type <= SDL_EVENT_WINDOW_LAST) {
            app::ReadClientSize();
        }
    }
    logx::Flush();
    kernel::Shutdown(0);
}

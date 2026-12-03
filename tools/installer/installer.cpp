// I-Ninja Installer. One exe: this program with a zip of the port appended (make_installer.py), then the footer
// "INJPAYLD" and the zip's size. It holds none of the game: the player gives it their own disc image.
// Run in the folder the game should live in, it leaves:
//   ININJA.exe      starts the game (a small launcher, launcher.cpp)
//   Save Data\      the console's hard drive: saved games
//   game\           the port itself, its compiler for the first start, settings, logs, and assets\<the disc image>
// Running it again over an install updates the port and keeps saves and settings.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <commdlg.h>
#include <shellapi.h>

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>

namespace {

const wchar_t kTitle[] = L"I-Ninja Installer";
constexpr UINT kStatus = WM_APP + 1, kDone = WM_APP + 2;

HWND g_window = nullptr, g_label = nullptr;
std::wstring g_top, g_iso, g_error;

std::wstring Dir(const std::wstring& path) { return path.substr(0, path.find_last_of(L"\\/")); }
std::wstring Name(const std::wstring& path) { return path.substr(path.find_last_of(L"\\/") + 1); }
bool Exists(const std::wstring& path) { return GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES; }

void Status(const std::wstring& text) { SendMessageW(g_window, kStatus, 0, LPARAM(text.c_str())); }

bool Fail(const std::wstring& what) {
    wchar_t code[64];
    swprintf(code, 64, L" (Windows error %lu)", GetLastError());
    g_error = what + code;
    return false;
}

// an Xbox disc image has this at 0x10000 of its game partition, which a full dump of the disc has 0x18300000 in
bool LooksLikeXboxDisc(const std::wstring& path) {
    HANDLE f = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (f == INVALID_HANDLE_VALUE) return false;
    bool found = false;
    for (int64_t start : {0x10000ll, 0x18310000ll, 0x0FDA0000ll}) {
        LARGE_INTEGER at;
        at.QuadPart = start;
        char magic[20] = {};
        DWORD got = 0;
        if (SetFilePointerEx(f, at, nullptr, FILE_BEGIN) && ReadFile(f, magic, 20, &got, nullptr) && got == 20 &&
            !std::memcmp(magic, "MICROSOFT*XBOX*MEDIA", 20))
            found = true;
    }
    CloseHandle(f);
    return found;
}

// the zip at this exe's end, written out to a file
bool WritePayload(const std::wstring& zip) {
    wchar_t self[MAX_PATH];
    GetModuleFileNameW(nullptr, self, MAX_PATH);
    HANDLE in = CreateFileW(self, GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (in == INVALID_HANDLE_VALUE) return Fail(L"The installer could not read itself.");
    LARGE_INTEGER size, at;
    GetFileSizeEx(in, &size);
    struct {
        char magic[8];
        uint64_t bytes;
    } footer{};
    DWORD got = 0;
    at.QuadPart = size.QuadPart - 16;
    SetFilePointerEx(in, at, nullptr, FILE_BEGIN);
    ReadFile(in, &footer, 16, &got, nullptr);
    if (got != 16 || std::memcmp(footer.magic, "INJPAYLD", 8) || footer.bytes > uint64_t(size.QuadPart) - 16) {
        CloseHandle(in);
        SetLastError(0);
        return Fail(L"This installer is incomplete: its files are missing. Download it again.");
    }
    at.QuadPart = size.QuadPart - 16 - int64_t(footer.bytes);
    SetFilePointerEx(in, at, nullptr, FILE_BEGIN);
    HANDLE out = CreateFileW(zip.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
    if (out == INVALID_HANDLE_VALUE) {
        CloseHandle(in);
        return Fail(L"Could not write to the temporary folder.");
    }
    static char buffer[1 << 20];
    bool ok = true;
    for (uint64_t left = footer.bytes; left && ok;) {
        DWORD want = DWORD(std::min<uint64_t>(left, sizeof buffer)), put = 0;
        ok = ReadFile(in, buffer, want, &got, nullptr) && got == want && WriteFile(out, buffer, got, &put, nullptr) && put == got;
        left -= want;
    }
    CloseHandle(in);
    CloseHandle(out);
    return ok || Fail(L"Could not write to the temporary folder.");
}

// Windows' own tar unpacks the zip
bool Unpack(const std::wstring& zip, const std::wstring& into) {
    wchar_t system[MAX_PATH];
    GetSystemDirectoryW(system, MAX_PATH);
    std::wstring command = L"\"" + std::wstring(system) + L"\\tar.exe\" -xf \"" + zip + L"\" -C \"" + into + L"\"";
    STARTUPINFOW si{sizeof si};
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(nullptr, command.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi))
        return Fail(L"Could not start Windows' tar.exe to unpack the files (it comes with Windows 10 and 11).");
    WaitForSingleObject(pi.hProcess, INFINITE);
    DWORD code = 1;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    if (code) {
        SetLastError(0);
        return Fail(L"Unpacking the files into " + into + L" failed. Close the game if it is running, and check that this folder can be written to.");
    }
    return true;
}

DWORD CALLBACK CopyProgress(LARGE_INTEGER total, LARGE_INTEGER done, LARGE_INTEGER, LARGE_INTEGER, DWORD, DWORD, HANDLE, HANDLE,
                            LPVOID) {
    static int shown = -1;
    int percent = total.QuadPart ? int(done.QuadPart * 100 / total.QuadPart) : 0;
    if (percent != shown) {
        shown = percent;
        Status(L"Copying the disc image: " + std::to_wstring(percent) + L"%");
    }
    return PROGRESS_CONTINUE;
}

// the disc image into game\assets: a hard link where the drive allows it (instant, no extra space), else a copy
bool PlaceDisc(const std::wstring& assets) {
    std::wstring target = assets + L"\\" + Name(g_iso);
    if (!lstrcmpiW(target.c_str(), g_iso.c_str())) return true;
    DeleteFileW(target.c_str());
    if (CreateHardLinkW(target.c_str(), g_iso.c_str(), nullptr)) return true;
    Status(L"Copying the disc image: 0%");
    if (!CopyFileExW(g_iso.c_str(), target.c_str(), CopyProgress, nullptr, nullptr, 0)) {
        Fail(L"Could not copy the disc image into " + assets + L". Check that the drive has room for it.");
        DeleteFileW(target.c_str());
        return false;
    }
    return true;
}

bool Install() {
    const std::wstring game = g_top + L"\\game", saves = g_top + L"\\Save Data";
    wchar_t temp[MAX_PATH];
    GetTempPathW(MAX_PATH, temp);
    std::wstring zip = std::wstring(temp) + L"ininja_port_" + std::to_wstring(GetCurrentProcessId()) + L".zip";

    Status(L"Unpacking the port...");
    if (!CreateDirectoryW(game.c_str(), nullptr) && GetLastError() != ERROR_ALREADY_EXISTS)
        return Fail(L"Could not create " + game + L". Put the installer in a folder you can write to.");
    bool ok = WritePayload(zip) && Unpack(zip, game);
    DeleteFileW(zip.c_str());
    if (!ok) return false;

    Status(L"Adding the disc image...");
    CreateDirectoryW((game + L"\\assets").c_str(), nullptr);
    if (!PlaceDisc(game + L"\\assets")) return false;

    // saves of an install that kept them inside the port's folder move up; the port is told where they are
    Status(L"Setting up the save data...");
    if (!Exists(saves)) {
        if (!Exists(game + L"\\hdd") || !MoveFileW((game + L"\\hdd").c_str(), saves.c_str())) CreateDirectoryW(saves.c_str(), nullptr);
    }
    HANDLE f = CreateFileW((game + L"\\hdd_path.txt").c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
    if (f == INVALID_HANDLE_VALUE) return Fail(L"Could not write into " + game + L".");
    const char where[] = "..\\Save Data\r\n";
    DWORD put = 0;
    WriteFile(f, where, sizeof where - 1, &put, nullptr);
    CloseHandle(f);

    // the launcher, beside the installer
    if (!MoveFileExW((game + L"\\_top\\ININJA.exe").c_str(), (g_top + L"\\ININJA.exe").c_str(), MOVEFILE_REPLACE_EXISTING))
        return Fail(L"Could not put ININJA.exe into " + g_top + L". Close the game if it is running.");
    RemoveDirectoryW((game + L"\\_top").c_str());
    return true;
}

DWORD WINAPI Worker(void*) {
    bool ok = Install();
    PostMessageW(g_window, kDone, ok, 0);
    return 0;
}

LRESULT CALLBACK Proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case kStatus:
            SetWindowTextW(g_label, reinterpret_cast<const wchar_t*>(lp));
            return 0;
        case kDone:
            DestroyWindow(hwnd);
            PostQuitMessage(int(wp));
            return 0;
        case WM_CLOSE:
            return 0;  // not while files are being written
        case WM_CTLCOLORSTATIC:
            SetBkMode(HDC(wp), TRANSPARENT);
            return LRESULT(GetSysColorBrush(COLOR_WINDOW));
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

// the disc image: dropped on the installer, lying beside it, or picked
bool ChooseDisc(const wchar_t* argument) {
    if (argument && *argument && Exists(argument)) {
        g_iso = argument;
        return true;
    }
    WIN32_FIND_DATAW found;
    for (const wchar_t* where : {L"\\*.iso", L"\\game\\assets\\*.iso"}) {
        HANDLE h = FindFirstFileW((g_top + where).c_str(), &found);
        if (h == INVALID_HANDLE_VALUE) continue;
        FindClose(h);
        g_iso = Dir(g_top + where) + L"\\" + found.cFileName;
        std::wstring ask = L"Use this disc image?\n\n" + g_iso;
        int answer = MessageBoxW(nullptr, ask.c_str(), kTitle, MB_YESNOCANCEL | MB_ICONQUESTION);
        if (answer == IDYES) return true;
        if (answer == IDCANCEL) return false;
    }
    wchar_t path[1024] = L"";
    OPENFILENAMEW ofn{sizeof ofn};
    ofn.lpstrFilter = L"Xbox disc image (*.iso)\0*.iso\0All files\0*.*\0";
    ofn.lpstrFile = path;
    ofn.nMaxFile = 1024;
    ofn.lpstrTitle = L"Choose your I-Ninja (USA) disc image";
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    if (!GetOpenFileNameW(&ofn)) return false;
    g_iso = path;
    return true;
}

}  // namespace

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int) {
    wchar_t self[MAX_PATH];
    GetModuleFileNameW(nullptr, self, MAX_PATH);
    g_top = Dir(self);

    std::wstring intro =
        L"This installs the PC port of I-Ninja into the folder this installer is in:\n\n" + g_top +
        L"\n\nIt does not contain the game. You need your own disc image (.iso) of I-Ninja (USA) for the original Xbox, "
        L"which you will be asked for next.\n\nAfterwards the folder holds ININJA.exe to start the game, Save Data with "
        L"your saved games, and game with everything else.";
    int argc = 0;
    wchar_t** argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    // --quiet (after the disc image): no questions, for unattended installs
    const bool quiet = argc > 2 && !lstrcmpiW(argv[2], L"--quiet");
    if (!quiet && MessageBoxW(nullptr, intro.c_str(), kTitle, MB_OKCANCEL | MB_ICONINFORMATION) != IDOK) return 0;

    if (!ChooseDisc(argc > 1 ? argv[1] : nullptr)) return 0;
    if (!quiet && !LooksLikeXboxDisc(g_iso)) {
        std::wstring ask = Name(g_iso) + L" does not look like an original Xbox disc image. Use it anyway?";
        if (MessageBoxW(nullptr, ask.c_str(), kTitle, MB_YESNO | MB_ICONWARNING) != IDYES) return 0;
    }

    WNDCLASSW wc{};
    wc.lpfnWndProc = Proc;
    wc.hInstance = instance;
    wc.hCursor = LoadCursorW(nullptr, IDC_WAIT);
    wc.hbrBackground = GetSysColorBrush(COLOR_WINDOW);
    wc.lpszClassName = L"ININJA_INSTALLER";
    RegisterClassW(&wc);
    const int w = 460, h = 130;
    g_window = CreateWindowW(wc.lpszClassName, kTitle, WS_OVERLAPPED | WS_CAPTION, (GetSystemMetrics(SM_CXSCREEN) - w) / 2,
                             (GetSystemMetrics(SM_CYSCREEN) - h) / 2, w, h, nullptr, nullptr, instance, nullptr);
    g_label = CreateWindowW(L"STATIC", L"Starting...", WS_CHILD | WS_VISIBLE | SS_CENTER, 20, 32, w - 56, 40, g_window, nullptr,
                            instance, nullptr);
    SendMessageW(g_label, WM_SETFONT, WPARAM(GetStockObject(DEFAULT_GUI_FONT)), TRUE);
    ShowWindow(g_window, SW_SHOW);
    CloseHandle(CreateThread(nullptr, 0, Worker, nullptr, 0, nullptr));

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    if (!msg.wParam) {
        if (!quiet) MessageBoxW(nullptr, (L"The installation did not finish.\n\n" + g_error).c_str(), kTitle, MB_ICONERROR);
        return 1;
    }
    if (quiet) return 0;
    const wchar_t done[] =
        L"I-Ninja is installed.\n\nStart it with ININJA.exe. The first start prepares the game code from your disc image, "
        L"which takes a few minutes and happens once.\n\nStart the game now?";
    if (MessageBoxW(nullptr, done, kTitle, MB_YESNO | MB_ICONINFORMATION) == IDYES)
        ShellExecuteW(nullptr, L"open", (g_top + L"\\ININJA.exe").c_str(), nullptr, g_top.c_str(), SW_SHOW);
    return 0;
}

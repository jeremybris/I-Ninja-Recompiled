// ININJA.exe beside the installer: starts the port in the game folder, with the arguments it was given.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <string>

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR arguments, int) {
    wchar_t self[MAX_PATH];
    GetModuleFileNameW(nullptr, self, MAX_PATH);
    std::wstring top(self);
    top.resize(top.find_last_of(L'\\'));
    const std::wstring game = top + L"\\game", exe = game + L"\\ININJA.exe";
    std::wstring command = L"\"" + exe + L"\"";
    if (arguments && *arguments) command += L" " + std::wstring(arguments);
    STARTUPINFOW si{sizeof si};
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(exe.c_str(), command.data(), nullptr, nullptr, FALSE, 0, nullptr, game.c_str(), &si, &pi)) {
        MessageBoxW(nullptr, (L"The game was not found in\n" + game + L"\n\nRun I-Ninja Installer.exe in this folder first.").c_str(),
                    L"I-Ninja", MB_ICONERROR);
        return 1;
    }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return 0;
}

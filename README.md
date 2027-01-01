# I-Ninja - XBE Recomp

An unofficial native PC port of the original Xbox version of I-Ninja, with extended graphics options and other enhancements.

<a href="https://recomplauncher.com"><picture><source media="(prefers-color-scheme: dark)" srcset="https://recomplauncher.com/assets/press/launcher/badge-light.svg"><img alt="Get it on RecompLauncher" src="https://recomplauncher.com/assets/press/launcher/badge-dark.svg" height="48"></picture></a>

This port was created using the [Xbox XBE Recomp](https://github.com/TGP482/XboxXBE-Recomp) tool.

> [!NOTE]
> This project does not include any game assets. You must provide the files from your own legally acquired copy of the game to install or build.

## Installation

You need your own disc image (`.iso`) of I-Ninja (USA) for the original Xbox, or its extracted files. Three ways, from the [releases](../../releases):

- **RecompLauncher** - install it from [RecompLauncher](https://recomplauncher.com) and pick your disc image when asked. The launcher prepares the game and shows the settings on the game's page.
- **Installer** - put `I-Ninja Installer.exe` in an empty folder, run it and give it your disc image. Afterwards the folder holds `ININJA.exe`, `Save Data` with your saved games, and `game` with everything else. Running it again in the same folder updates the port and keeps saves and settings.
- **Zip** - unzip `I-Ninja-Recompiled-v...-Windows-x64.zip` anywhere, put your disc image in its `assets` folder (or start it with `ININJA.exe --game "path to the .iso"`) and run `ININJA.exe`.

The first start compiles the game code for your PC, this only happens once per release. The disc image is not moved or changed.

## Features

The options are in the game's own Options screen, in the Recomp group below Reset Options, and in an overlay opened with F1 or Back + Start.

### Display
- **Resolution** - the desktop's, or smaller.
- **Aspect Ratio** - 4:3, 16:10, 16:9, 21:9 and 32:9, with a wider view instead of a stretched one. From about 2:1 the dimming behind menus stops short of the left and right edges.
- **Frame Rate** - 30 and 60, and above 60 up to the display's refresh rate by drawing interpolated frames between the game's 60 Hz steps.
- **HDR** - HDR10 output on displays with HDR turned on in Windows.

### Graphics
- **Anti-Aliasing** - supersampling, 2x and 4x.
- **Anisotropic Filter** - up to 16x.

### Controller
Supports Xbox, PlayStation and Switch controllers, with hot plugging and rumble.
- **Invert X / Y 3rd Person** and **Invert X / Y 1st Person** - the right stick reversed, set separately for the normal view and for the first person view (hold the left trigger while standing still).

### General
- **Skip Intro Videos**
- **Show Frame Rate**
- **Language** - the ten most spoken languages, set from your system's language on the first start. The USA disc has English text only, so for now the others are placeholders that play in English.

### Cheats
The game's cheats as switches, with no button codes to enter: the Cheats row at the top of the Recomp group opens them. All are off until you turn them on.
- **Big Heads**, **Infinite Rage**, **Infinite Ammo**, **Infinite Continues** - stay on, also after a restart, until you turn them off.
- **Sword Upgrade** - upgrades the sword by one level.
- **Complete Mission** - completes the mission you are in. It happens in the pause menu of a normal mission: turned on anywhere else, it waits until you are there.

The button codes still work in the pause menu, and the switches follow them.

### Saves from Other Versions
- Saved games of the PlayStation 2 version (Action Replay Max `.max`, or the bare `BASLUS-20705` file) and of the GameCube version (`.gcs`, `.gci`, `.sav`) are converted at start. Put the file in the `Import` folder inside the saved games folder (`Save Data\Import` when installed, `hdd\Import` when unzipped) and start the game: each saved game goes to the first empty place in Load Game.

### Miscellaneous
- Quit Game in the pause menu closes the game, after the game's own Yes/No question.
- **Boot Splash** - Place a `splash.png` (or `.bmp`) beside the exe to display a splash screen at launch.

## System Requirements

### Minimum
- **OS**
  - Windows 10 64-bit
  - Linux, 64-bit x86 (see [Linux](#linux))
- **GPU** with support for Direct3D 12, Direct3D 11 or Vulkan 1.3 (Vulkan 1.3 on Linux)

## Building

Everything needed to change the port or its installer is in this repository; [docs/EDITING.md](docs/EDITING.md) says where things are and how the hooks work.

### 1. Clone the Repository
Clone this repository using [Git](https://git-scm.com/).

### 2. Add the Required Game Files
Place your extracted game data files in the `assets` folder. `default.xbe` must be there, with the game's folders beside it.

### 3. Install Dependencies
Install Visual Studio 2022 with **Desktop development with C++**, **C++ Clang tools for Windows** and **C++ CMake tools for Windows** (`build.bat` offers to add the last two).

### 4. Build the Project
Run `build.bat`. The first build recompiles the game and takes a while. The exe is written to `out\build\release`.

### 5. Build the Installer
Run `tools\installer\make_installer.cmd`. It writes the installer and the zip of a release into `dist`, the zip with `recomplauncher.json` at its top.

## Linux

The port also builds and runs natively on 64-bit x86 Linux. It draws with Vulkan, takes its window, input and sound from SDL, and builds the game's code on first start with the system's Clang, so `clang` must be installed to play. HDR, the Direct3D renderers and system link play are Windows only.

To build it, on Ubuntu:

```sh
sudo apt install clang lld cmake ninja-build git pkg-config libx11-dev libxext-dev libxrandr-dev libxcursor-dev libxi-dev libxfixes-dev libxss-dev libxtst-dev libxkbcommon-dev libwayland-dev wayland-protocols libdecor-0-dev libpipewire-0.3-dev libpulse-dev libasound2-dev libudev-dev libdbus-1-dev
tools/linux/build.sh
```

The program is written to `out/build/linux-release`; put the game in an `assets` folder beside it and run `./ININJA`. `tools/linux/package.sh` packs a release into `dist`. A release runs on systems with a C library at least as new as the one it was built on, so build on the oldest system you want to support.

It has been run in a window on Ubuntu under WSL with a software Vulkan driver: the title screen, loading a save, play, the pause menu and Quit Game. A real graphics card, a controller, the keyboard, fullscreen and how the sound comes out have not been tried yet.

## Credits

- [Xbox XBE Recomp](https://github.com/TGP482/XboxXBE-Recomp), the recompiler and runtime this is built on.
- [XenonRecomp](https://github.com/hedge-dev/XenonRecomp) for the overridable function layout and instruction hooks.
- [Zydis](https://github.com/zyantific/zydis) for decoding x86 instructions, [toml++](https://github.com/marzer/tomlplusplus) for the configs, [Dear ImGui](https://github.com/ocornut/imgui) for the settings overlay and [SDL](https://github.com/libsdl-org/SDL) for the window, input and controllers.

## License

The port's own code is under the [MIT License](LICENSE). The toolkit in `sdk` has its own [license](sdk/LICENSE), and the third-party components are listed in `sdk/THIRD_PARTY.txt`. The game itself is not part of this project.

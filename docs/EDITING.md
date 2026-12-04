# Editing the port

Everything the port is made of is in this repository. The only things that are not are the game itself and what is
derived from it: the recompiled game code (`generated/`), which the build writes from your own `default.xbe`, and
the game's files (`assets/`).

## Where things are

| Path | What it is |
| --- | --- |
| `config/game.toml` | The recompiler's config for `default.xbe`: the XDK symbols it found, and the `[[hook]]` entries that call into the port's code at an instruction address. |
| `src/game/` | Code that runs inside the game: replaced functions and hooks. It is compiled with the recompiled game code into `ININJA.dll`. |
| `src/game/hooks.cpp` | Replaced functions (disc check, sound stubs, intro video skip). |
| `src/game/options_rows.cpp` | The Recomp rows in the game's own Options screen. |
| `src/game/hfr.cpp` | Frame rates above 60: extra draws with objects and camera blended between two game steps. |
| `src/game/aspect.cpp` | Aspect ratios: projection, HUD, sprite and text width factors. |
| `src/common/` | Code of the exe: the option list (`recomp_options.cpp`), the F1 overlay (`recomp_menu.cpp`), the game's description (`game_info.cpp`). |
| `sdk/` | [Xbox XBE Recomp](https://github.com/TGP482/XboxXBE-Recomp) 0.1.0, the recompiler (`sdk/tools`) and the runtime (`sdk/runtime`), with this port's changes: HDR10 output, any aspect ratio, `hdd_path.txt`. |
| `tools/installer/` | The installer (`installer.cpp`), the launcher it puts beside itself (`launcher.cpp`) and the script that packs them (`make_installer.py`). |
| `tools/xiso.py` | Lists and extracts an Xbox disc image, to fill `assets/`. |
| `run_test.ps1` | Runs a build for a while with scripted controller input and saves captures of the window. |

## Building

1. Extract your disc image into `assets`: `python tools\xiso.py extract "I-Ninja (USA).iso" assets`. `assets\default.xbe` must exist.
2. Run `build.bat` (asks to install missing Visual Studio components), or `build_bg.cmd release` when Visual Studio
   Build Tools 2022 and LLVM are installed already. The exe is `out\build\release\ININJA.exe`.
3. Run `tools\installer\make_installer.cmd` for `dist\I-Ninja Installer.exe`.

Keep the checkout in a short path (such as `C:\src\ininja`): the build's folders run deep.

After a change to `src/game` or `config/game.toml`, the first start of the new exe rebuilds `ININJA.dll`.

## Changing the game's behaviour

Two ways, both in `src/game`:

- **Replace a function.** `X86_FUNC(sub_0007E06E) { ... }` is used in place of the recompiled function at that
  address; `__imp__sub_0007E06E` is the original, to call through to.
- **Hook an instruction.** In `config/game.toml`:

  ```toml
  [[hook]]
  at = 0x5DBB9
  call = "HfrSteps"
  ```

  and in a `.cpp` file `void HfrSteps(X86Context& ctx, uint8_t* base)`. `ctx` holds the registers, `base + address`
  is the game's memory. `kernel::CallGuest(ctx, address, {args})` calls a game function.

## Adding an option

Add a row to the tables in `src/common/recomp_options.cpp` and, if it has to be saved, a key in
`src/common/game_info.cpp`. The row then shows in both the game's Options screen and the overlay.

## What is known about the game

Addresses are in `default.xbe` (USA), as loaded.

| Address | What |
| --- | --- |
| `0x5DB80` | Main loop. Fixed 60 Hz step; `0x26AF0` returns the steps to run (in `eax` at `0x5DBB9`), `0x5D8D0` draws (called at `0x5DC21`). |
| `0x5E9F0` | Builds the camera's projection; calls the perspective function `0xA4260` at `0x5EA55`. Field of view at `edi+0x88`, aspect at `edi+0x80`. |
| `0x15C494` | Pointer to the camera object, world matrix at `+0x80`. |
| `0x151910` | Pointer to the display mode, 2 is widescreen. |
| `0x1192C4`, `0x110018` | The floats 0.75 and 4/3 that the HUD is scaled by in widescreen. `0x1192C4` is also read by code that is not about the screen (`0x13A65`, `0x2E1FF`, `0x2E93B`). |
| `0x111588` | 0.83, the field of view factor for widescreen. |
| `0x645C0` | Flushes the renderer's queue. Lists at renderer `+0x77C` and `+0x44734`, matrix pool at `+0xC770`. |
| `0x62A70` | Draws the queued text. Queue: next pointer `0x144638`, count `0x142630`; fonts listed from `0x14463C`. |
| `0x134D0`, `0xE2147` | The movie player's open, and `XMVDecoder_GetNextFrame`. |

## Known limits

- From about 2:1, the sprites that dim the whole screen behind menus stop short of the left and right edges.
- Interpolated frames are matched by object and draw order; an object that is drawn differently from one step to
  the next is shown without blending.

## RecompLauncher

`recomplauncher.json` tells [RecompLauncher](https://recomplauncher.com) how to set the game up and start it, and
which settings to show. `make_installer.py` puts it at the top of the release zip. Keep it in step with the code:

- `ININJA.exe --game=<path>` takes the disc image or the game's folder in place of `assets`.
- `ININJA.exe --prepare --game=<path>` builds the game code with no window, prints `progress <0..1> <text>` lines
  and exits; `progress 1 Already built` when there is nothing to do.
- With the `RECOMPLAUNCHER_DATA` environment variable set, saves (`hdd`), `settings.toml`, `logs`, `CrashDumps`
  and `textures` are kept in that folder instead of beside the exe.
- A new option in `recomp_options.cpp` wants a row in the file's `settings`, with the key `settings.toml` has for it.

Without those arguments and that variable, the game behaves as before.

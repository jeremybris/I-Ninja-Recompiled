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
| `src/game/cheats.cpp` | The game's cheats as switches of the Cheats menu. |
| `src/game/quit.cpp` | Quit Game in the pause menu closes the program instead of going back to the title screen. |
| `src/game/hfr.cpp` | Frame rates above 60: extra draws with objects and camera blended between two game steps. |
| `src/game/aspect.cpp` | Aspect ratios: projection, HUD, sprite and text width factors. |
| `src/common/` | Code of the exe: the option list (`recomp_options.cpp`), the F1 overlay (`recomp_menu.cpp`), the game's description (`game_info.cpp`). |
| `src/common/save_import.cpp` | Converts PlayStation 2 and GameCube saves left in `hdd/Import` into the Xbox save, before the game starts. |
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

## Language

The Recomp menu's Language row lists the ten most spoken languages (`kLanguages` in `src/common/recomp_options.cpp`). The first start sets it from the system's language (`app::SystemLanguage`) and saves it as `language` in `settings.toml`; after that only the player changes it. The game is started with the console language setting of the choice (`app::g_console_language`, what `ExQueryNonVolatileSetting` answers), as a console would. The USA disc has English text alone, so every choice plays in English: the others are placeholders until there is text for them. A translation would fill the language's text slots and set the number at `0x151920`.

## Cheats

The pause menu's script, `PauseMenu_Cheats` (in `09.vol`), holds the button codes and what each cheat does. The cheats that are on are bits of script global `0x45`; a completed code runs one function of the script that switches the bit, sets some of the game's values, plays a sound and shows a message. A code is entered while paused, with the triggers held:

| Cheat | Bit | Code on the Xbox | Message |
| --- | --- | --- | --- |
| Infinite Rage | `0x2` | hold L: Y X Y X X X | Infinite Rage! |
| Infinite Ammo | `0x4` | hold R: Y X Y X X Y X Y | Infinite Ammo! |
| Infinite Continues | `0x20` | hold L: X X X, hold R: X X X, hold L+R: Y Y Y | Infinite Continues! |
| Coordinates (a debug display) | `0x40` | hold L: X X X, hold R: X X X, hold L: X X X | Coordinates |
| Mission Complete | `0x80` | hold R: X X X X, hold L: Y Y, hold R: X X | Mission Complete! |
| Sword Upgrade | `0x100` | hold L+R: X X X Y Y X X X | Sword Upgrade! |
| Big Heads | `0x200` | hold R: Y Y Y Y, hold L: Y Y, hold L+R: Y X Y | Ooops was that your head? |

`src/game/cheats.cpp` makes the game follow the rows of the Cheats menu. While the pause menu is up, its script stands between two passes of its loop; a change is handed to it by pointing it at the end of its own code check, with the cheat's bit and message in the variables that check leaves them in, so the script does all of it. With no pause menu the file sets the bit, the values and the message to the heads itself. Complete Mission is the one cheat the file cannot do alone, so it waits for a mission's pause menu. The four cheats that stay on are kept in `settings.toml` (`cheat_...`). The Coordinates cheat has no row.

`ININJA_CHEATS="45:0 60:4"` changes a row (counted from 0) at that second after the start, and `ININJA_CHEATS_LOG=1` writes what the file does to `cheats.log`; `ININJA_MEMDUMP="32,36"` writes the game's memory at those seconds to `memdump0.bin`, `memdump1.bin`. The test script takes held buttons too: `ININJA_SCRIPT="43-45.3:r 43.3:y"`; its names are the buttons, `l` and `r` for the triggers, `white` and `black`, `fwd` `sback` `sleft` `sright` for the left stick and `rup` `rdown` `rleft` `rright` for the right one.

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
| `0x2F940` | Places a line of text in its box. In widescreen it moves right-aligned and centred text by 0.25 and 0.125 of the box width (`0x10FECC`, `0x10FEC8`, floats other code reads too), to make up for the 0.75. |
| `0x111588` | 0.83, the field of view factor for widescreen. |
| `0x151920` | The language number every text is picked by: a localized string object has one text pointer per language from `+4`. Set by the script native `0x3D850`; the config reader `0x317F0` (`cdgame.txt`, `LANGUAGE`) fills a field nothing reads. On the USA disc 0 and 1 are English, 2 to 4 are English stubs marked `()`, 5 to 10 are empty, and the console's language setting changes nothing. |
| `0x488E0` | The script interpreter. A script object keeps its script at `+0x1A8` (name at `+4` of that, first code at `+0xC`, entry at `+8`), where it runs on from at `+0x1AC`, its call stack at `+0x1B0` and its variables at `+0x1B4`. |
| `0x151AE4` | The live script objects: 512 of handle and object. |
| `0x152AE8` | The script globals, 4 bytes each. `0x45` holds the cheats that are on, `0x5D` is not 0 in a hub, `0x21` is the buttons held. |
| `Camera` variable `0x55` | `0x100` while the first person view is up, 0 in the normal view. `cheats.cpp` reads it for the first person invert switches. |
| `0x393E0`, `0x39430`, `0x39400` | Script natives that set and get one of the game's values, and set a flag (`0x11` is the sword's level). `0x3B820` sends a message to every object of a script's name. |
| `0x645C0` | Flushes the renderer's queue. Lists at renderer `+0x77C` and `+0x44734`, matrix pool at `+0xC770`. |
| `0x62A70` | Draws the queued text. Queue: next pointer `0x144638`, count `0x142630`; fonts listed from `0x14463C`. |
| `0x134D0`, `0xE2147` | The movie player's open, and `XMVDecoder_GetNextFrame`. |

## Saved games

`hdd/E/UDATA/4e4d000f/80482ECC5634/save.dat` is 0x5C58 bytes, then their HMAC-SHA1 with a key of 16 zero bytes.
The bytes are three places of 0x1EC8 each: a `u32` that is 1 when the place is used, then the 0x1EC4 bytes the
game copies to and from the progress at `*0x15C3D0` (load `0x766F0`, save `0x76830`).

The PlayStation 2 file `BASLUS-20705cardx` holds the same bytes. The GameCube file holds them from 0x3044 of its
data, big-endian. What differs in a place, by offset:

| Offset | What |
| --- | --- |
| `0x04` | Options, bytes. Xbox: vibration, a flag, three volumes. PlayStation 2 and GameCube: four flags, then the three volumes. |
| `0x0C` | `u32` and `float` values. |
| `0x20` | Three level names of 8 bytes, as `10-00`. |
| `0x38` | `u32` values to `0x1038`. `0xB8` is the count Load Game shows; `0x100` is the place in the level to start from (the importer writes 0: with the 3 of the saves it was tested with, this version starts the ninja out at sea). |
| `0x1038` | Bytes: bit arrays. |
| `0x1438` | 128 records of a level name (8 bytes) and two `u16`. |
| `0x1A38` | Four `u16`, bytes from `0x1A40`, four `u16` at `0x1EC0`. |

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

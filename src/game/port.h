// Port settings shared between the game hooks, the Recomp menu and game_info.cpp. All are kept in settings.toml.
#pragma once

#include <cstdint>

extern bool g_skip_intro_videos;  // the boot logo movies (dolby.xmv, logo.xmv) are not played
extern bool g_invert_camera_x;    // right stick left/right reversed in the third person view
extern bool g_invert_camera_y;    // right stick up/down reversed in the third person view
extern bool g_invert_first_person_x, g_invert_first_person_y;  // the same in the first person view (left trigger)
bool FirstPerson();               // the first person view is up (hfr.cpp)
extern bool g_show_fps;           // frame rate in the top left corner
extern uint32_t g_aspect_ratio;   // 0 the display's own shape, then 4:3, 16:10, 16:9, 21:9, 32:9
constexpr uint32_t kLanguageUnset = 0xFFFF;
extern uint32_t g_language;       // which of the Recomp menu's languages; kLanguageUnset until the first start chose
extern bool g_cheat_big_heads, g_cheat_infinite_rage, g_cheat_infinite_ammo, g_cheat_infinite_continues;  // cheats.cpp
extern uint32_t g_frame_rate;     // frames per second shown; the game itself always runs 60 steps a second

// the Recomp options, as both menus show them: an On/Off flag or one of a list of values
// saves of the GameCube and PlayStation 2 versions in <hdd>\Import, into free slots of the save (save_import.cpp)
void ImportSaves(const wchar_t* hdd);

namespace recomp_opt {

int Count();                  // the rows there are, of both pages
int Rows(int page);           // a page's rows: 0 the options, 1 the cheats
int Row(int page, int n);     // its row at that place
const char* Title(int page);
int Opens(int i);             // the page a row opens with the A button, -1 for the other rows
const char* Label(int i);
const char* Help(int i);
bool IsToggle(int i);
bool On(int i);              // a toggle
const char* Value(int i);    // a value row's current value
int Choices(int i);          // a row that opens as a list: how many it lists, 0 for the other rows
const char* Choice(int i, int n);
int Chosen(int i);
void Choose(int i, int n);
void Change(int i, int dir);  // -1 left (On, or the value before), 1 right (Off, or the value after), 0 the A button
uint32_t FrameRate();        // g_frame_rate as it can be shown: no more than the display's refresh rate with vsync
void Apply();                // after the settings load

}  // namespace recomp_opt

// the game's cheats, as rows of the Cheats menu (cheats.cpp)
namespace cheats {

int Count();
const char* Label(int i);
const char* Help(int i);
bool On(int i);                // one that is done once is On while it waits to be done
void Change(int i, int dir);  // as recomp_opt::Change

}  // namespace cheats

namespace recomp_menu {

// the controller as polled, before the game sees it; true while the menu is open and the game must get nothing
bool Pad(uint16_t buttons, bool a, bool b);
void Draw(double fps, bool window_focused);  // each frame inside the ImGui frame

}  // namespace recomp_menu

void AspectFrame(uint8_t* base);  // once a pass of the main loop: the game's widescreen mode and constants
void CheatsFrame(uint8_t* base);  // once a pass of the main loop: the cheats are looked at in it
bool RecompRowsShown();           // the game's Options screen is up

// the Recomp rows in the Options screen of the game take the pad while the selection is on them
void RecompRowsPad(uint16_t& buttons, uint8_t& a_button, int16_t& lx, int16_t& ly);

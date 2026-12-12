// Any aspect ratio. The game knows two shapes: 4:3, and 16:9 when the console is set to widescreen (mode 2 at
// *0x151910). In widescreen it draws the same 640 x 480 frame, to be stretched by the TV, and makes up for it:
//   - the 3D view gets an aspect of 16/9 and 0.83 of its vertical field of view (sub_0005E9F0);
//   - the HUD, text and sprites are drawn 0.75 as wide (the float at 0x1192C4 and two immediates), and what is
//     measured across the screen counts it 4/3 as wide (the float at 0x110018).
//   - text in a box is moved right by the room the narrower drawing leaves (sub_0002F940).
// The port keeps the game in widescreen mode and gives it the shape the frame is shown at (app::Aspect) in place
// of 16:9: the projection's aspect, and (4/3) / aspect and aspect / (4/3) for the two factors. A wider picture
// shows more to the sides, with the height of view 16:9 has.
// Not handled: sprites made to cover the whole screen (the dimming behind menus) are sized for 16:9 at most, so
// from about 2:1 they stop short of the left and right edges.
#include <cmath>
#include <cstring>

#include "app/app.h"
#include "xdk/hle.h"

#include "port.h"

namespace {

constexpr uint32_t kMode = 0x151910;       // pointer to the display mode, 2 is widescreen
constexpr uint32_t kNarrow = 0x1192C4;     // 0.75: also read by code that has nothing to do with the screen
constexpr uint32_t kWiden = 0x110018;      // 4/3: only read for widescreen
constexpr uint32_t kShiftRight = 0x10FECC; // 0.25 and 0.125: how far a line of text moves right in its box when it
constexpr uint32_t kShiftCentre = 0x10FEC8; // is drawn 0.75 as wide; both are read by other code too
constexpr float kFovWide = 0.83f;          // the game's own factor for 16:9 (0x111588)

float Narrow() { return (4.0f / 3.0f) / app::Aspect(); }

bool Wide(uint8_t* base) {
    uint32_t mode = *(uint32_t*)(base + kMode);
    return mode >= 0x10000 && mode < 0x7FF0000 && *(uint32_t*)(base + mode) == 2;
}

void Put(uint8_t* base, uint32_t at, float v) { std::memcpy(base + at, &v, 4); }

}  // namespace

void AspectFrame(uint8_t* base) {
    uint32_t mode = *(uint32_t*)(base + kMode);
    if (mode < 0x10000 || mode >= 0x7FF0000) return;
    *(uint32_t*)(base + mode) = 2;
    Put(base, kWiden, 1.0f / Narrow());
}

// sub_0005E9F0 is about to build the projection: (out, field of view, aspect, near, far) on the stack, the camera
// settings in edi with the field of view at +0x88 and the aspect at +0x80
void AspectProjection(X86Context& ctx, uint8_t* base) {
    if (!Wide(base)) return;
    float aspect = app::Aspect(), fov;
    std::memcpy(&fov, base + ctx.edi + 0x88, 4);
    // from 4:3 to 16:9 the height of view goes from all of it to the game's 0.83, and stays there beyond
    float t = (aspect - 4.0f / 3.0f) / (16.0f / 9.0f - 4.0f / 3.0f);
    t = t < 0 ? 0 : t > 1 ? 1 : t;
    fov *= 1.0f + (kFovWide - 1.0f) * t;
    Put(base, ctx.esp + 4, fov);
    Put(base, ctx.esp + 8, aspect);
    Put(base, ctx.edi + 0x80, aspect);
}

// before a widescreen read of the 0.75, and before one that is not about the screen
void AspectWide(X86Context& ctx, uint8_t* base) { Put(base, kNarrow, Narrow()); }
void AspectPlain(X86Context& ctx, uint8_t* base) { Put(base, kNarrow, 0.75f); }

// sub_0002F940 places a line of text in a box of the width at this+0xC, in widescreen moved right by what the
// narrower drawing leaves free: all of it for right-aligned text, half for centred. Before and after those reads.
void AspectShiftRight(X86Context& ctx, uint8_t* base) { Put(base, kShiftRight, 1.0f - Narrow()); }
void AspectShiftRightDone(X86Context& ctx, uint8_t* base) { Put(base, kShiftRight, 0.25f); }
void AspectShiftCentre(X86Context& ctx, uint8_t* base) { Put(base, kShiftCentre, (1.0f - Narrow()) / 2); }
void AspectShiftCentreDone(X86Context& ctx, uint8_t* base) { Put(base, kShiftCentre, 0.125f); }

// sub_00061C10 has just set its sprite's width factor at ecx+0x90
void AspectSprite(X86Context& ctx, uint8_t* base) {
    if (Wide(base)) Put(base, ctx.ecx + 0x90, Narrow());
}

// sub_00062A70, drawing the queued text, has its width factor at esp+0x24
void AspectText(X86Context& ctx, uint8_t* base) {
    if (Wide(base)) Put(base, ctx.esp + 0x24, Narrow());
}

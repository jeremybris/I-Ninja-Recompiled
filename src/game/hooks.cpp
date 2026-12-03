// Hooks for default.xbe (I-Ninja, USA). A strong definition replaces the recompiled function at that address;
// __imp__sub_XXXXXXXX is the original.
#include "xdk/hle.h"

#include <algorithm>
#include <cctype>
#include <string>

#include "port.h"

// XAPI startup, 0x7E06E: the certificate's media check. This title's certificate also asks for the disc's
// security structure (READ DVD STRUCTURE, 0x664 bytes) to be read and verified, which only a real drive with
// the original disc answers; a failure reboots to the dashboard before T: and U: are mounted. The game files
// in assets stand in for that disc, so the check passes.
X86_FUNC(sub_0007E06E) {
    kernel::Return(ctx, 0, 0);  // STATUS_SUCCESS, no stack arguments
}

// DSOUND 0xC316A, IDirectSound_AddRef (.XTLID B0036): the SDK replaces the DirectSound device with a host
// object that has no guest vtable, and has no AddRef of its own, so the original would read a null vtable.
X86_FUNC(sub_000C316A) {
    kernel::Return(ctx, 2, 1);
}

// DSOUND 0xC6615, IDirectSound_CreateSoundStream(device, desc, stream, outer) (.XTLID B003B): the SDK only
// replaces the DirectSoundCreateStream(desc, stream) form at 0xC691E, so forward to it.
X86_FUNC(sub_000C6615) {
    uint32_t desc = kernel::R32(ctx.esp + 8), out = kernel::R32(ctx.esp + 12);
    uint32_t r = kernel::CallGuest(ctx, 0xC691E, {desc, out});
    kernel::Return(ctx, r, 4);
}

// DSOUND 3D and pitch setters the SDK does not implement. Their original code would walk the real DirectSound
// objects, which do not exist here, so they report success and do nothing. The names follow the .XTLID order
// (provisional); the argument counts are read from each function's ret.
#define DSOUND_STUB(address, stack_args)   \
    X86_FUNC(sub_##address) {              \
        kernel::Return(ctx, 0, stack_args); \
    }
DSOUND_STUB(000C4402, 2)  // B0076 IDirectSoundBuffer_SetPitch
DSOUND_STUB(000C540B, 4)  // B0061 IDirectSoundBuffer_SetConeAngles
DSOUND_STUB(000C542F, 5)  // B0062 IDirectSoundBuffer_SetConeOrientation
DSOUND_STUB(000C5464, 3)  // B0063 IDirectSoundBuffer_SetConeOutsideVolume
DSOUND_STUB(000C54CC, 3)  // B0073 IDirectSoundBuffer_SetMode
DSOUND_STUB(000C5556, 3)  // B0065 IDirectSoundBuffer_SetDistanceFactor
DSOUND_STUB(000C557A, 3)  // B0066 IDirectSoundBuffer_SetDopplerFactor
DSOUND_STUB(000C559E, 3)  // B007A IDirectSoundBuffer_SetRolloffFactor
DSOUND_STUB(000C44F3, 2)  // B0099 IDirectSoundStream_SetPitch
DSOUND_STUB(000C5606, 2)  // B0098 IDirectSoundStream_SetOutputBuffer
DSOUND_STUB(000C5640, 3)  // B0097 IDirectSoundStream_SetMode
DSOUND_STUB(000C5697, 4)  // B009B IDirectSoundStream_SetRolloffCurve

// Skipping the boot logo movies. The movie player's open(path, ...) at 0x134D0 must succeed, a failure is
// shown as the dirty disc screen, so a skipped movie opens normally and XMVDecoder_GetNextFrame(decoder,
// surface, result, time) at 0xE2147 then reports XMV_ENDOFFILE (2) on its first frame, which the player takes
// as a movie that has played to its end. Story cutscenes are not touched.
static bool g_skip_this_movie = false;

X86_EXTERN_FUNC(__imp__sub_000134D0);
X86_FUNC(sub_000134D0) {
    std::string path;
    for (uint32_t p = kernel::R32(ctx.esp + 4); path.size() < 260; p++) {
        char c = char(kernel::G<uint8_t>(p));
        if (!c) break;
        path += char(std::tolower(static_cast<unsigned char>(c)));
    }
    auto ends = [&](const char* name) {
        std::string n = name;
        return path.size() >= n.size() && path.compare(path.size() - n.size(), n.size(), n) == 0;
    };
    g_skip_this_movie = g_skip_intro_videos && (ends("dolby.xmv") || ends("logo.xmv"));
    __imp__sub_000134D0(ctx, base);
}

X86_EXTERN_FUNC(__imp__sub_000E2147);
X86_FUNC(sub_000E2147) {
    if (g_skip_this_movie) {
        kernel::W32(kernel::R32(ctx.esp + 12), 2);
        kernel::Return(ctx, 0, 4);
        return;
    }
    __imp__sub_000E2147(ctx, base);
}

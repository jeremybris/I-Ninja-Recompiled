// Frame rates above 60. The game's main loop (sub_0005DB80) runs its logic in steps of 1/60 s and draws once
// per pass, so it cannot show more than 60 different frames a second by itself. Above 60 the port has the loop
// run exactly one step per pass and calls the game's draw function (sub_0005D8D0) more than once per step. Each
// extra frame shows a moment between the step before and this one:
//   - the camera's world matrix is blended before the draw derives its view and projection from it;
//   - the draw fills a queue of models, each with its matrices copied into one pool; when the queue is complete
//     (sub_000645C0 is about to draw it) each entry's matrices are blended with the same entry's of the step
//     before. Entries are matched by object and model.
// What the draw builds itself from the current step (particles, the HUD) is shown as it is.
// ININJA_HFR_LOG=1 logs what was matched, to the game's log.
#include "core/host.h"

#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "app/app.h"
#include "core/log.h"
#include "xdk/hle.h"

#include "port.h"

namespace {

constexpr uint32_t kDraw = 0x5D8D0;        // the frame: camera, queue, draw, swap
constexpr uint32_t kCameraPtr = 0x15C494;  // the camera: its world matrix at +0x80
constexpr uint32_t kCameraWorld = 0x80;
// the renderer (ecx of sub_000645C0): two lists of 28 byte entries that point into the matrix pool
constexpr uint32_t kList1 = 0x77C, kList1Count = 0xAF60;      // {object, model, matrices, count, ...}
constexpr uint32_t kList2 = 0x44734, kList2Count = 0x4EF18;   // {model, matrices, count, object, ...}
constexpr uint32_t kPool = 0xC770, kPoolEnd = 0x44730, kEntry = 28, kMaxEntries = 0x600;

struct Matrix {
    float m[16];  // rows: three axes, then the position
};

struct Key {
    uint32_t object, model, list, nth;
    bool operator==(const Key&) const = default;
};
struct KeyHash {
    size_t operator()(const Key& k) const {
        uint64_t h = k.object * 0x9E3779B97F4A7C15ull;
        h ^= (k.model + 0x7F4A7C15u) * 0xC2B2AE3D27D4EB4Full;
        h ^= (uint64_t(k.list) << 40) ^ (uint64_t(k.nth) << 44);
        return size_t(h ^ (h >> 29));
    }
};
using Snapshot = std::unordered_map<Key, std::vector<Matrix>, KeyHash>;

bool g_active = false;      // in a pass of the main loop above 60
bool g_recorded = false;    // this step's matrices are in g_now
float g_t = 1.0f;           // where the frame being drawn lies between the step before (0) and this one (1)
double g_phase = 0.0;       // the last frame shown, in steps past the step before
Snapshot g_before, g_now;
Matrix g_camera_before, g_camera_now, g_camera_saved;
bool g_camera_has_before = false, g_camera_has_now = false, g_camera_written = false, g_cut = false;
uint32_t g_camera_at = 0;
bool g_log_now = false;
uint32_t g_stat_matched = 0, g_stat_new = 0, g_stat_jumped = 0;

bool Logging() {
    static const bool on = std::getenv("ININJA_HFR_LOG") != nullptr;
    return on;
}

// the same thing a step apart: its axes still point much the same way and it has not gone far
bool Near(const Matrix& a, const Matrix& b, float reach) {
    for (int r = 0; r < 3; r++) {
        const float* x = a.m + r * 4;
        const float* y = b.m + r * 4;
        float dot = x[0] * y[0] + x[1] * y[1] + x[2] * y[2];
        float xx = x[0] * x[0] + x[1] * x[1] + x[2] * x[2], yy = y[0] * y[0] + y[1] * y[1] + y[2] * y[2];
        if (dot < 0.5f * std::sqrt(xx * yy)) return false;
    }
    float dx = a.m[12] - b.m[12], dy = a.m[13] - b.m[13], dz = a.m[14] - b.m[14];
    return dx * dx + dy * dy + dz * dz < reach * reach;
}

void Blend(const Matrix& a, const Matrix& b, float t, Matrix& out) {
    for (int i = 0; i < 16; i++) out.m[i] = a.m[i] + (b.m[i] - a.m[i]) * t;
}

// how far the camera is from an object's position
float Distance(const Matrix& m) {
    float dx = m.m[12] - g_camera_now.m[12], dy = m.m[13] - g_camera_now.m[13], dz = m.m[14] - g_camera_now.m[14];
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}

void RestoreCamera(uint8_t* base) {
    if (g_camera_written) std::memcpy(base + g_camera_at, &g_camera_saved, sizeof(Matrix));
    g_camera_written = false;
}

void Reset() {
    g_before.clear();
    g_now.clear();
    g_camera_has_before = g_camera_has_now = false;
    g_recorded = false;
    g_phase = 0.0;
}

void List(uint8_t* base, uint32_t self, uint32_t first, uint32_t count_at, uint32_t list, std::unordered_set<uint32_t>& done,
          std::unordered_map<uint64_t, uint32_t>& seen) {
    uint32_t count = *(uint32_t*)(base + self + count_at);
    if (count > kMaxEntries) return;
    const uint32_t pool = self + kPool, pool_end = self + kPoolEnd;
    for (uint32_t i = 0; i < count; i++) {
        const uint32_t* e = (const uint32_t*)(base + self + first + i * kEntry);
        uint32_t object = list == 1 ? e[0] : e[3], model = list == 1 ? e[1] : e[0];
        uint32_t at = list == 1 ? e[2] : e[1], n = list == 1 ? e[3] : e[2];
        if (at < pool || n == 0 || n > 256 || at + n * 64 > pool_end) continue;
        if (!done.insert(at).second) continue;  // an entry of the other list with the same matrices
        Key key{object, model, list, seen[uint64_t(object) << 32 | model]++};
        Matrix* m = (Matrix*)(base + at);
        std::vector<Matrix> now(m, m + n);
        if (g_t < 1.0f && !g_cut) {
            auto it = g_before.find(key);
            if (it == g_before.end() || it->second.size() != n) {
                g_stat_new++;
            } else {
                // a step moves a thing a little; one that went far in a step was put somewhere else
                float reach = 2.0f + 0.25f * Distance(now[0]);
                for (uint32_t j = 0; j < n; j++) {
                    if (Near(it->second[j], now[j], reach)) {
                        Blend(it->second[j], now[j], g_t, m[j]);
                        g_stat_matched++;
                    } else {
                        if (Logging() && g_stat_jumped < 6 && g_log_now) {
                            const Matrix& a = it->second[j];
                            const Matrix& b = now[j];
                            LOGR("hfr: jumped obj %08X model %08X list %u nth %u m %u/%u: (%.2f %.2f %.2f) -> (%.2f %.2f %.2f), camera %.1f away, x axis (%.2f %.2f %.2f) -> (%.2f %.2f %.2f)",
                                 object, model, list, key.nth, j, n, a.m[12], a.m[13], a.m[14], b.m[12], b.m[13], b.m[14], Distance(b),
                                 a.m[0], a.m[1], a.m[2], b.m[0], b.m[1], b.m[2]);
                        }
                        g_stat_jumped++;
                    }
                }
            }
        }
        if (!g_recorded) g_now.emplace(key, std::move(now));
    }
}

// Text is not drawn where the game asks for it: each string goes into a buffer, linked from its font, and the draw
// function shows what is there and empties it. A frame that is not the step's last puts the text back.
constexpr uint32_t kTextNext = 0x144638, kTextCount = 0x142630, kFonts = 0x14463C, kFontNext = 0x24;
struct TextQueue {
    uint32_t next, count, heads[32];
};

void Text(uint8_t* base, TextQueue& q, bool save) {
    uint32_t* next = (uint32_t*)(base + kTextNext);
    uint32_t* count = (uint32_t*)(base + kTextCount);
    if (save) q.next = *next, q.count = *count;
    else *next = q.next, *count = q.count;
    uint32_t font = *(uint32_t*)(base + kFonts);
    for (int i = 0; i < 32 && font >= 0x10000 && font < 0x7FF0000; i++, font = *(uint32_t*)(base + font + kFontNext)) {
        if (save) q.heads[i] = *(uint32_t*)(base + font);
        else *(uint32_t*)(base + font) = q.heads[i];
    }
}

}  // namespace

// the main loop has the number of steps since its last pass in eax: above 60 it is always one
void HfrSteps(X86Context& ctx, uint8_t* base) {
    AspectFrame(base);
    CheatsFrame(base);
    if (recomp_opt::FrameRate() > 60) ctx.eax = 1;
}

// before the main loop's call of the draw function: the frames before the step's last one
void HfrFrames(X86Context& ctx, uint8_t* base) {
    uint32_t rate = recomp_opt::FrameRate();
    if (rate <= 60) {
        if (g_active) Reset();
        g_active = false;
        g_t = 1.0f;
        app::Get().fps_cap = rate;
        return;
    }
    g_active = true;
    g_before = std::move(g_now);
    g_now.clear();
    g_camera_before = g_camera_now;
    g_camera_has_before = g_camera_has_now;
    g_camera_has_now = false;
    g_recorded = false;
    g_cut = false;

    // frames are 60/rate steps apart; those up to this step are drawn now
    const double step = 60.0 / rate;
    std::vector<float> frames;
    while (g_phase + step <= 1.0 + 1e-6) {
        g_phase += step;
        frames.push_back(float(std::min(g_phase, 1.0)));
    }
    g_phase -= 1.0;
    if (frames.empty()) frames.push_back(1.0f);

    app::Get().fps_cap = rate;  // each of them swaps, and is paced there
    if (Logging()) {
        static uint32_t n = 0;
        g_log_now = n % 120 == 1;
        if (n++ % 120 == 0)
            LOGR("hfr: %u fps, %zu frames this step, last step matched %u new %u jumped %u, cut %d", rate, frames.size(),
                 g_stat_matched, g_stat_new, g_stat_jumped, int(g_cut));
    }
    g_stat_matched = g_stat_new = g_stat_jumped = 0;
    uint32_t eax = ctx.eax, edx = ctx.edx;
    for (size_t i = 0; i + 1 < frames.size(); i++) {
        g_t = frames[i];
        if (std::getenv("ININJA_HFR_T")) g_t = float(std::atof(std::getenv("ININJA_HFR_T")));
        TextQueue text;
        Text(base, text, true);
        ctx.ecx = ctx.edi;
        kernel::CallGuest(ctx, kDraw, {});
        RestoreCamera(base);
        Text(base, text, false);
    }
    g_t = frames.back();
    // ININJA_HFR_T=0.5: every frame is an in-between one at that point, so a capture shows one
    static const char* force = std::getenv("ININJA_HFR_T");
    if (force) g_t = float(std::atof(force));
    ctx.eax = eax, ctx.edx = edx;
    ctx.ecx = ctx.edi;
}

// after it
void HfrFramesDone(X86Context& ctx, uint8_t* base) {
    if (!g_active) return;
    RestoreCamera(base);
    g_t = 1.0f;
    app::Get().fps_cap = 60;  // what else swaps (loading screens, movies) keeps its own pace
}

// in the draw function, before it works out the view from the camera
void HfrCamera(X86Context& ctx, uint8_t* base) {
    if (!g_active) return;
    uint32_t camera = *(uint32_t*)(base + kCameraPtr);
    if (camera < 0x10000 || camera >= 0x7FF0000) return;
    g_camera_at = camera + kCameraWorld;
    Matrix now;
    std::memcpy(&now, base + g_camera_at, sizeof now);
    if (!g_camera_has_now) {
        g_camera_now = now;
        g_camera_has_now = true;
        // a camera that turned or went far in one step has cut to another view: nothing is blended across it
        g_cut = !g_camera_has_before || !Near(g_camera_before, now, 25.0f);
    }
    if (g_t >= 1.0f || g_cut) return;
    g_camera_saved = now;
    Matrix blended;
    Blend(g_camera_before, now, g_t, blended);
    std::memcpy(base + g_camera_at, &blended, sizeof blended);
    g_camera_written = true;
}

// the draw queue is complete
void HfrQueue(X86Context& ctx, uint8_t* base) {
    if (!g_active) return;
    uint32_t self = ctx.ecx;
    if (self < 0x10000 || self >= 0x7F00000) return;
    std::unordered_set<uint32_t> done;
    std::unordered_map<uint64_t, uint32_t> seen;
    List(base, self, kList1, kList1Count, 1, done, seen);
    List(base, self, kList2, kList2Count, 2, done, seen);
    g_recorded = true;
}

// The game's script interpreter (ASL, sub_000488E0) calls native functions as fn(strat, [result,] args).
// ININJA_ASL_TRACE=1 logs each distinct call that passes a string, to asl_trace.log beside the exe.
#include "core/host.h"

#include <cstdio>
#include <cstdlib>
#include <map>
#include <set>
#include <string>

#include "xdk/hle.h"

void RecompRowsNative(X86Context& ctx, uint8_t* base, uint32_t strat, uint32_t args);
void QuitNative(X86Context& ctx, uint8_t* base, uint32_t args);
void CheatsNative(X86Context& ctx, uint8_t* base, uint32_t object);

namespace {

bool Printable(const uint8_t* base, uint32_t p, std::string& out) {
    if (p < 0x10000 || p >= 0x7FF0000 || !host::Readable(base + p, 81)) return false;
    out.clear();
    for (int i = 0; i < 80; i++) {
        uint8_t c = base[p + i];
        if (!c) return out.size() >= 3;
        if ((c < 0x20 && c != 1 && c != 0xE && c != 0xF) || c > 0x7E) return false;
        out += char(c);
    }
    return true;
}

void Trace(X86Context& ctx, uint8_t* base, uint32_t strat, uint32_t args, char site) {
    RecompRowsNative(ctx, base, strat, args);
    QuitNative(ctx, base, args);
    CheatsNative(ctx, base, strat);
    static const bool on = std::getenv("ININJA_ASL_TRACE") != nullptr;
    if (!on) return;
    static FILE* f = std::fopen("asl_trace.log", "w");
    static std::set<std::string> seen;
    if (!f) return;
    std::string line, s;
    char buf[64];
    bool any = false;
    for (int i = 0; i < 8; i++) {
        uint32_t v = !host::Readable(base + args + i * 4, 4) ? 0 : *(uint32_t*)(base + args + i * 4);
        uint32_t loc = v >= 0x10000 && v < 0x7FF0000 && host::Readable(base + v, 8) ? *(uint32_t*)(base + v + 4) : 0;
        if (Printable(base, loc, s)) {
            line += " L\"" + s + "\"";
        } else if (Printable(base, v, s)) {
            line += " \"" + s + "\"";
            any = true;
        } else {
            std::snprintf(buf, sizeof buf, " %X", v);
            line += buf;
        }
    }
    // "2:<seconds>": every call after that time, at most 60 distinct per native
    static const char* mode = std::getenv("ININJA_ASL_TRACE");
    static const bool all = mode[0] == '2' || mode[0] == '3';
    static const bool window = mode[0] == '3';  // "3:<seconds>": everything for a tenth of a second
    static const double after = all && mode[1] == ':' ? std::atof(mode + 2) : 0;
    static const ULONGLONG t0 = GetTickCount64();
    static std::map<uint32_t, int> counts;
    double t = (GetTickCount64() - t0) / 1000.0;
    if (!any && !all) return;
    if (all && t < after) return;
    std::snprintf(buf, sizeof buf, "%c %06X strat %07X script %07X:", site, ctx.eax, strat, *(uint32_t*)(base + strat + 0x1A8));
    std::string key = std::string(buf, 9) + line;
    if (window && t > after + 0.1) return;
    if (!window && !seen.insert(key).second) return;
    if (!window && all && ++counts[ctx.eax] > 60) return;
    std::fprintf(f, "%7.2f ", t);
    std::fprintf(f, "%s%s\n", buf, line.c_str());
    std::fflush(f);
}

uint32_t Stack(X86Context& ctx, uint8_t* base, int slot) { return *(uint32_t*)(base + ctx.esp + slot * 4); }

}  // namespace

void AslNativeA(X86Context& ctx, uint8_t* base) { Trace(ctx, base, Stack(ctx, base, 0), ctx.edi, 'A'); }
void AslNativeB(X86Context& ctx, uint8_t* base) { Trace(ctx, base, Stack(ctx, base, 0), ctx.edi, 'B'); }
void AslNativeC(X86Context& ctx, uint8_t* base) { Trace(ctx, base, Stack(ctx, base, 0), Stack(ctx, base, 2), 'C'); }
void AslNativeD(X86Context& ctx, uint8_t* base) { Trace(ctx, base, Stack(ctx, base, 0), Stack(ctx, base, 1), 'D'); }

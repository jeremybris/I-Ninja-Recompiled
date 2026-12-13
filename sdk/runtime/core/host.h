#pragma once
// The Windows names that code built for both systems is written with: windows.h itself on Windows, and on Linux the
// few types and calls of it that code uses, over the C++ library and POSIX.
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <thread>
#include <utility>
#include <vector>

using BYTE = uint8_t;
using WORD = uint16_t;
using DWORD = uint32_t;
using UINT = uint32_t;
using UINT32 = uint32_t;
using LONG = int32_t;
using ULONGLONG = uint64_t;
using HRESULT = int32_t;
using HWND = void*;
using HMONITOR = void*;

struct RECT {
    LONG left, top, right, bottom;
};

enum D3D_PRIMITIVE_TOPOLOGY {
    D3D_PRIMITIVE_TOPOLOGY_UNDEFINED = 0,
    D3D_PRIMITIVE_TOPOLOGY_POINTLIST = 1,
    D3D_PRIMITIVE_TOPOLOGY_LINELIST = 2,
    D3D_PRIMITIVE_TOPOLOGY_LINESTRIP = 3,
    D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST = 4,
    D3D_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP = 5,
};

// compiled shader code, counted as a COM object is
struct ID3DBlob {
    std::vector<uint8_t> bytes;
    std::atomic<uint32_t> refs{1};
    void* GetBufferPointer() { return bytes.data(); }
    size_t GetBufferSize() { return bytes.size(); }
    uint32_t AddRef() { return ++refs; }
    uint32_t Release() {
        uint32_t left = --refs;
        if (!left) delete this;
        return left;
    }
};

namespace Microsoft::WRL {
template <class T>
class ComPtr {
public:
    ComPtr() = default;
    ComPtr(std::nullptr_t) {}
    ComPtr(T* p) : p_(p) {
        if (p_) p_->AddRef();
    }
    ComPtr(const ComPtr& o) : ComPtr(o.p_) {}
    ComPtr(ComPtr&& o) noexcept : p_(std::exchange(o.p_, nullptr)) {}
    ~ComPtr() { Reset(); }
    ComPtr& operator=(const ComPtr& o) {
        ComPtr(o).Swap(*this);
        return *this;
    }
    ComPtr& operator=(ComPtr&& o) noexcept {
        ComPtr(std::move(o)).Swap(*this);
        return *this;
    }
    void Swap(ComPtr& o) { std::swap(p_, o.p_); }
    void Reset() {
        if (T* p = std::exchange(p_, nullptr)) p->Release();
    }
    void Attach(T* p) {
        Reset();
        p_ = p;
    }
    T* Get() const { return p_; }
    T* operator->() const { return p_; }
    explicit operator bool() const { return p_ != nullptr; }

private:
    T* p_ = nullptr;
};
}  // namespace Microsoft::WRL

// a std::filesystem::path's c_str() is wide on Windows alone
inline FILE* _wfopen(const char* path, const wchar_t* mode) {
    char narrow[8] = {};
    for (int i = 0; i < 7 && mode[i]; i++) narrow[i] = char(mode[i]);
    return std::fopen(path, narrow);
}
inline int _fseeki64(FILE* f, int64_t at, int from) { return fseeko(f, off_t(at), from); }
inline int64_t _ftelli64(FILE* f) { return ftello(f); }
inline uint64_t GetTickCount64() {
    using namespace std::chrono;
    return uint64_t(duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count());
}
inline void Sleep(uint32_t ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); }

// the keys app::KeyHeld is asked by; letters and digits are their own characters
enum : int {
    VK_BACK = 0x08, VK_TAB = 0x09, VK_RETURN = 0x0D, VK_SHIFT = 0x10, VK_CONTROL = 0x11, VK_MENU = 0x12,
    VK_ESCAPE = 0x1B, VK_SPACE = 0x20, VK_LEFT = 0x25, VK_UP = 0x26, VK_RIGHT = 0x27, VK_DOWN = 0x28,
    VK_F1 = 0x70, VK_F2, VK_F3, VK_F4, VK_F5, VK_F6, VK_F7, VK_F8, VK_F9, VK_F10, VK_F11, VK_F12,
    VK_LSHIFT = 0xA0, VK_RSHIFT, VK_LCONTROL, VK_RCONTROL, VK_LMENU, VK_RMENU,
};
#endif

namespace host {
// the calling thread's name, as debuggers and crash reports show it
void NameThread(const char* name);
// a thread with a stack of that many bytes reserved, left to run on its own
void StartThread(size_t stack, void (*entry)(void*), void* arg);
// size bytes at p can be read without a fault
bool Readable(const void* p, size_t size);
}  // namespace host

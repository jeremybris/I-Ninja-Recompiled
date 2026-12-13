#include "core/host.h"

#ifndef _WIN32
#include <pthread.h>
#include <sys/uio.h>
#include <unistd.h>
#endif

namespace host {

#ifdef _WIN32

void NameThread(const char* name) {
    wchar_t wide[64];
    size_t i = 0;
    for (; name[i] && i < 63; i++) wide[i] = wchar_t(name[i]);
    wide[i] = 0;
    using Fn = HRESULT(WINAPI*)(HANDLE, PCWSTR);
    static Fn set = reinterpret_cast<Fn>(
        reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "SetThreadDescription")));
    if (set) set(GetCurrentThread(), wide);
}

void StartThread(size_t stack, void (*entry)(void*), void* arg) {
    struct Start {
        void (*entry)(void*);
        void* arg;
    };
    auto run = [](void* p) -> DWORD {
        Start s = *static_cast<Start*>(p);
        delete static_cast<Start*>(p);
        s.entry(s.arg);
        return 0;
    };
    HANDLE h = ::CreateThread(nullptr, stack, run, new Start{entry, arg}, STACK_SIZE_PARAM_IS_A_RESERVATION, nullptr);
    if (h) ::CloseHandle(h);
}

bool Readable(const void* p, size_t size) { return !IsBadReadPtr(p, size); }

#else

// the kernel copies the bytes and says EFAULT where a read would fault
bool Readable(const void* p, size_t size) {
    char copy[256];
    for (size_t done = 0; done < size;) {
        size_t part = size - done < sizeof(copy) ? size - done : sizeof(copy);
        iovec to{copy, part}, from{const_cast<char*>(static_cast<const char*>(p)) + done, part};
        if (process_vm_readv(getpid(), &to, 1, &from, 1, 0) != ssize_t(part)) return false;
        done += part;
    }
    return true;
}

void NameThread(const char* name) {
    char text[16] = {};  // the kernel keeps 15 characters
    for (int i = 0; i < 15 && name[i]; i++) text[i] = name[i];
    pthread_setname_np(pthread_self(), text);
}

void StartThread(size_t stack, void (*entry)(void*), void* arg) {
    struct Start {
        void (*entry)(void*);
        void* arg;
    };
    auto run = [](void* p) -> void* {
        Start s = *static_cast<Start*>(p);
        delete static_cast<Start*>(p);
        s.entry(s.arg);
        return nullptr;
    };
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setstacksize(&attr, stack);
    pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
    pthread_t thread;
    pthread_create(&thread, &attr, run, new Start{entry, arg});
    pthread_attr_destroy(&attr);
}

#endif

}  // namespace host

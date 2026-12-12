#pragma once

#include <windows.h>
#include <intrin.h>
#include <cstdint>
#include <cstddef>
#include <cstring>

namespace Mem {

inline HANDLE g_self = nullptr;

inline void Init() {}

inline bool ReadRaw(uintptr_t addr, void* dst, size_t n) {
    if (!addr || !dst || !n) return false;
    __try {
        memcpy(dst, reinterpret_cast<const void*>(addr), n);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

inline bool WriteRaw(uintptr_t addr, const void* src, size_t n) {
    if (!addr || !src || !n) return false;
    __try {
        memcpy(reinterpret_cast<void*>(addr), src, n);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

template <typename T>
inline T Read(uintptr_t addr) {
    T v{};
    ReadRaw(addr, &v, sizeof(T));
    return v;
}

template <typename T>
inline bool Write(uintptr_t addr, const T& v) {
    return WriteRaw(addr, &v, sizeof(T));
}

inline bool RangeReadable(uintptr_t addr, size_t n) {
    if (!addr || !n) return false;
    const uintptr_t end = addr + n;
    if (end < addr) return false;
    uintptr_t p = addr;
    while (p < end) {
        MEMORY_BASIC_INFORMATION mbi{};
        if (VirtualQuery(reinterpret_cast<const void*>(p), &mbi, sizeof(mbi)) != sizeof(mbi))
            return false;
        if (mbi.State != MEM_COMMIT) return false;
        const DWORD prot = mbi.Protect & 0xFF;
        if (prot == PAGE_NOACCESS || prot == PAGE_GUARD) return false;
        const uintptr_t regionEnd =
            reinterpret_cast<uintptr_t>(mbi.BaseAddress) + mbi.RegionSize;
        if (regionEnd <= p) return false;
        p = regionEnd;
    }
    return true;
}

inline bool Plausible(uintptr_t p) {
    return p > 0x10000ULL && p < 0x7FFFFFFFFFFFULL;
}

struct CountedWString {
    USHORT   Length;
    USHORT   MaximumLength;
    wchar_t* Buffer;
};

struct LdrEntry {
    LIST_ENTRY      InLoadOrderLinks;
    LIST_ENTRY      InMemoryOrderLinks;
    LIST_ENTRY      InInitializationOrderLinks;
    void*           DllBase;
    void*           EntryPoint;
    unsigned long   SizeOfImage;
    CountedWString  FullDllName;
    CountedWString  BaseDllName;
};

inline wchar_t FoldW(wchar_t c) {
    return (c >= L'A' && c <= L'Z') ? static_cast<wchar_t>(c - L'A' + L'a') : c;
}

inline uintptr_t ModuleBase(const char* ansiName) {
    wchar_t wanted[64]{};
    int n = 0;
    for (; ansiName[n] && n < 63; ++n) {
        const char c = ansiName[n];
        wanted[n] = static_cast<wchar_t>((c >= 'A' && c <= 'Z') ? c - 'A' + 'a' : c);
    }
    wanted[n] = L'\0';
    if (!n) return 0;

    auto* peb = reinterpret_cast<unsigned char*>(__readgsqword(0x60));
    if (!peb) return 0;
    auto* ldr = *reinterpret_cast<unsigned char**>(peb + 0x18);
    if (!ldr) return 0;
    auto* head = reinterpret_cast<LIST_ENTRY*>(ldr + 0x10);

    for (auto* cur = head->Flink; cur && cur != head; cur = cur->Flink) {
        auto* e = reinterpret_cast<LdrEntry*>(cur);
        const wchar_t* s = e->BaseDllName.Buffer;
        const unsigned len = e->BaseDllName.Length / sizeof(wchar_t);
        if (!s || len != static_cast<unsigned>(n)) continue;

        bool match = true;
        for (unsigned i = 0; i < len; ++i) {
            if (FoldW(s[i]) != wanted[i]) { match = false; break; }
        }
        if (match) return reinterpret_cast<uintptr_t>(e->DllBase);
    }
    return 0;
}

}

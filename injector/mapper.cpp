#include <windows.h>
#include <tlhelp32.h>
#include <cstdio>
#include <cwchar>
#include <cstring>
#include <cstdint>
#include <vector>

namespace {

struct PeInfo {
    std::uint64_t imageBase = 0;
    std::uint32_t sizeOfImage = 0;
    std::uint32_t sizeOfHeaders = 0;
    std::uint32_t entryPoint = 0;
    IMAGE_DATA_DIRECTORY reloc{};
    IMAGE_DATA_DIRECTORY imports{};
};

DWORD FindProcessId(const wchar_t* name) {
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return 0;
    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    DWORD pid = 0;
    if (Process32FirstW(snap, &pe)) {
        do {
            if (_wcsicmp(pe.szExeFile, name) == 0) { pid = pe.th32ProcessID; break; }
        } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);
    return pid;
}

uintptr_t FindModuleBase(DWORD pid, const wchar_t* name) {
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE | TH32CS_SNAPMODULE32, pid);
    if (snap == INVALID_HANDLE_VALUE) return 0;
    MODULEENTRY32W me{};
    me.dwSize = sizeof(me);
    uintptr_t base = 0;
    if (Module32FirstW(snap, &me)) {
        do {
            if (_wcsicmp(me.szModule, name) == 0) {
                base = reinterpret_cast<uintptr_t>(me.modBaseAddr);
                break;
            }
        } while (Module32NextW(snap, &me));
    }
    CloseHandle(snap);
    return base;
}

uintptr_t FindModuleBaseA(DWORD pid, const char* name) {
    wchar_t wide[160]{};
    for (int i = 0; name[i] && i < 159; ++i) wide[i] = static_cast<wchar_t>(name[i]);
    return FindModuleBase(pid, wide);
}

bool EnableDebugPrivilege() {
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, &token))
        return false;
    LUID luid{};
    if (!LookupPrivilegeValueW(nullptr, L"SeDebugPrivilege", &luid)) {
        CloseHandle(token);
        return false;
    }
    TOKEN_PRIVILEGES tp{};
    tp.PrivilegeCount = 1;
    tp.Privileges[0].Luid = luid;
    tp.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;
    bool ok = AdjustTokenPrivileges(token, FALSE, &tp, sizeof(tp), nullptr, nullptr) != FALSE;
    CloseHandle(token);
    return ok;
}

bool ReadFileBytes(const wchar_t* path, std::vector<std::uint8_t>& out) {
    HANDLE f = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                           FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER size{};
    if (!GetFileSizeEx(f, &size) || size.QuadPart <= 0 || size.QuadPart > 64 * 1024 * 1024) {
        CloseHandle(f);
        return false;
    }
    out.resize(static_cast<size_t>(size.QuadPart));
    DWORD got = 0;
    bool ok = ReadFile(f, out.data(), static_cast<DWORD>(out.size()), &got, nullptr) != FALSE;
    CloseHandle(f);
    return ok && got == out.size();
}

bool ParsePe(const std::vector<std::uint8_t>& file, PeInfo& pe) {
    if (file.size() < 0x200) return false;
    auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(file.data());
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) return false;

    const auto ntOff = static_cast<size_t>(dos->e_lfanew);
    if (ntOff + sizeof(IMAGE_NT_HEADERS64) > file.size()) return false;

    auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(file.data() + ntOff);
    if (nt->Signature != IMAGE_NT_SIGNATURE) return false;
    if (nt->FileHeader.Machine != IMAGE_FILE_MACHINE_AMD64) return false;
    if (!(nt->FileHeader.Characteristics & IMAGE_FILE_DLL)) return false;

    pe.imageBase     = nt->OptionalHeader.ImageBase;
    pe.sizeOfImage   = nt->OptionalHeader.SizeOfImage;
    pe.sizeOfHeaders = nt->OptionalHeader.SizeOfHeaders;
    pe.entryPoint    = nt->OptionalHeader.AddressOfEntryPoint;
    pe.reloc         = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_BASERELOC];
    pe.imports       = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    return pe.sizeOfImage > 0 && pe.sizeOfHeaders <= pe.sizeOfImage;
}

void ApplyRelocations(std::vector<std::uint8_t>& image, std::uint64_t delta) {
    if (!delta) return;

    auto* dos = reinterpret_cast<IMAGE_DOS_HEADER*>(image.data());
    auto* nt = reinterpret_cast<IMAGE_NT_HEADERS64*>(image.data() + dos->e_lfanew);
    const auto dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_BASERELOC];
    if (!dir.Size) return;

    const std::uint64_t end = static_cast<std::uint64_t>(dir.VirtualAddress) + dir.Size;
    std::uint64_t off = dir.VirtualAddress;

    while (off + sizeof(IMAGE_BASE_RELOCATION) <= end && off + 8 <= image.size()) {
        auto* block = reinterpret_cast<IMAGE_BASE_RELOCATION*>(image.data() + off);
        if (!block->SizeOfBlock || off + block->SizeOfBlock > image.size()) break;

        const auto count = (block->SizeOfBlock - sizeof(IMAGE_BASE_RELOCATION)) / sizeof(WORD);
        auto* entries = reinterpret_cast<WORD*>(image.data() + off + sizeof(IMAGE_BASE_RELOCATION));

        for (unsigned i = 0; i < count; ++i) {
            const WORD type = static_cast<WORD>(entries[i] >> 12);
            const WORD patchOff = static_cast<WORD>(entries[i] & 0x0FFF);
            if (type == IMAGE_REL_BASED_ABSOLUTE) continue;
            if (type != IMAGE_REL_BASED_DIR64) continue;

            const std::uint64_t target = static_cast<std::uint64_t>(block->VirtualAddress) + patchOff;
            if (target + 8 > image.size()) continue;
            auto* p = reinterpret_cast<std::uint64_t*>(image.data() + target);
            *p += delta;
        }
        off += block->SizeOfBlock;
    }
}

bool RemoteRead(HANDLE proc, std::uintptr_t addr, void* dst, std::size_t n) {
    if (!addr) return false;
    SIZE_T got = 0;
    return ReadProcessMemory(proc, reinterpret_cast<void*>(addr), dst, n, &got) && got == n;
}

void HideThread(HANDLE thread) {
    if (!thread) return;
    using Fn = LONG(NTAPI*)(HANDLE, ULONG, PVOID, ULONG);
    static Fn setInfo = nullptr;
    if (!setInfo) {
        HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
        if (ntdll) setInfo = reinterpret_cast<Fn>(GetProcAddress(ntdll, "NtSetInformationThread"));
    }
    if (setInfo) setInfo(thread, 17 , nullptr, 0);
}

bool RemoteLoad(HANDLE proc, DWORD, const char* dllName) {
    wchar_t wide[160]{};
    for (int i = 0; dllName[i] && i < 159; ++i) wide[i] = static_cast<wchar_t>(dllName[i]);

    void* pathRemote = VirtualAllocEx(proc, nullptr, sizeof(wide), MEM_COMMIT | MEM_RESERVE,
                                      PAGE_READWRITE);
    if (!pathRemote) return false;
    WriteProcessMemory(proc, pathRemote, wide, sizeof(wide), nullptr);

    HMODULE k32 = GetModuleHandleA("kernel32.dll");
    auto load = reinterpret_cast<LPTHREAD_START_ROUTINE>(GetProcAddress(k32, "LoadLibraryW"));
    HANDLE thread = CreateRemoteThread(proc, nullptr, 0, load, pathRemote, 0, nullptr);
    if (thread) {
        HideThread(thread);
        WaitForSingleObject(thread, 5000);
        CloseHandle(thread);
    }
    VirtualFreeEx(proc, pathRemote, 0, MEM_RELEASE);
    return thread != nullptr;
}

std::uint64_t RemoteExport(HANDLE proc, std::uintptr_t base, const char* name,
                           std::uint16_t ordinal) {
    IMAGE_DOS_HEADER dos{};
    if (!RemoteRead(proc, base, &dos, sizeof(dos)) || dos.e_magic != IMAGE_DOS_SIGNATURE) return 0;

    IMAGE_NT_HEADERS64 nt{};
    if (!RemoteRead(proc, base + dos.e_lfanew, &nt, sizeof(nt)) ||
        nt.Signature != IMAGE_NT_SIGNATURE) return 0;

    const auto dir = nt.OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXPORT];
    if (!dir.VirtualAddress || !dir.Size) return 0;

    IMAGE_EXPORT_DIRECTORY exp{};
    if (!RemoteRead(proc, base + dir.VirtualAddress, &exp, sizeof(exp))) return 0;

    std::vector<std::uint32_t> funcs(exp.NumberOfFunctions);
    if (!funcs.empty() && !RemoteRead(proc, base + exp.AddressOfFunctions,
                                      funcs.data(), funcs.size() * 4)) return 0;

    if (name) {
        std::vector<std::uint32_t> names(exp.NumberOfNames);
        std::vector<std::uint16_t> ords(exp.NumberOfNames);
        if (names.empty() || !RemoteRead(proc, base + exp.AddressOfNames, names.data(), names.size() * 4) ||
            !RemoteRead(proc, base + exp.AddressOfNameOrdinals, ords.data(), ords.size() * 2))
            return 0;

        for (std::uint32_t i = 0; i < exp.NumberOfNames; ++i) {
            char candidate[192]{};
            if (!RemoteRead(proc, base + names[i], candidate, sizeof(candidate))) continue;
            candidate[sizeof(candidate) - 1] = '\0';
            if (std::strcmp(candidate, name) != 0) continue;
            if (ords[i] >= funcs.size()) return 0;
            return base + funcs[ords[i]];
        }
        return 0;
    }

    const std::uint32_t index = ordinal - exp.Base;
    if (index >= funcs.size()) return 0;
    return base + funcs[index];
}

bool ResolveImports(std::vector<std::uint8_t>& image, std::uint32_t importRva,
                    HANDLE proc, DWORD pid) {
    if (!importRva) return true;

    auto* dos = reinterpret_cast<IMAGE_DOS_HEADER*>(image.data());
    auto* nt = reinterpret_cast<IMAGE_NT_HEADERS64*>(image.data() + dos->e_lfanew);
    const auto importSize = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT].Size;

    std::uint64_t off = importRva;
    const std::uint64_t limit = static_cast<std::uint64_t>(importRva) + importSize;

    while (off + sizeof(IMAGE_IMPORT_DESCRIPTOR) <= limit &&
           off + sizeof(IMAGE_IMPORT_DESCRIPTOR) <= image.size()) {
        auto* desc = reinterpret_cast<IMAGE_IMPORT_DESCRIPTOR*>(image.data() + off);
        if (!desc->Name) break;

        if (desc->Name >= image.size()) return false;
        const char* dllName = reinterpret_cast<const char*>(image.data() + desc->Name);

        std::uintptr_t remoteBase = FindModuleBaseA(pid, dllName);
        if (!remoteBase) {
            RemoteLoad(proc, pid, dllName);
            remoteBase = FindModuleBaseA(pid, dllName);
        }

        HMODULE localMod = nullptr;
        if (!remoteBase) {
            localMod = GetModuleHandleA(dllName);
            if (!localMod) localMod = LoadLibraryA(dllName);
        }
        if (!remoteBase && !localMod) {
            std::wprintf(L"  import module not resolvable: %hs\n", dllName);
            return false;
        }

        const std::uint32_t thunkRva = desc->OriginalFirstThunk ? desc->OriginalFirstThunk
                                                                : desc->FirstThunk;
        std::uint64_t t = thunkRva;
        std::uint64_t iat = desc->FirstThunk;
        std::size_t index = 0;

        while (t + 8 <= image.size()) {
            const std::uint64_t entry = *reinterpret_cast<std::uint64_t*>(image.data() + t);
            if (!entry) break;

            const char* fn = nullptr;
            std::uint16_t ord = 0;
            if (entry & IMAGE_ORDINAL_FLAG64) {
                ord = static_cast<std::uint16_t>(entry & 0xFFFF);
            } else {
                const std::uint64_t nameRva = entry + 2;
                if (nameRva >= image.size()) return false;
                fn = reinterpret_cast<const char*>(image.data() + nameRva);
            }

            std::uint64_t resolved = 0;
            if (remoteBase) {
                resolved = RemoteExport(proc, remoteBase, fn, ord);
            } else if (fn) {
                resolved = reinterpret_cast<std::uint64_t>(GetProcAddress(localMod, fn));
            }
            if (!resolved) {
                std::wprintf(L"  unresolved import #%zu in %hs\n", index, dllName);
                return false;
            }

            const std::uint64_t slot = iat + index * 8;
            if (slot + 8 > image.size()) return false;
            *reinterpret_cast<std::uint64_t*>(image.data() + slot) = resolved;

            t += 8;
            ++index;
        }
        off += sizeof(IMAGE_IMPORT_DESCRIPTOR);
    }
    return true;
}

std::uint32_t FindExport(const std::vector<std::uint8_t>& image, const char* wanted) {
    auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(image.data());
    auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(image.data() + dos->e_lfanew);
    const auto dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXPORT];
    if (!dir.Size || !dir.VirtualAddress) return 0;
    if (static_cast<std::uint64_t>(dir.VirtualAddress) + sizeof(IMAGE_EXPORT_DIRECTORY) > image.size())
        return 0;

    auto* exp = reinterpret_cast<const IMAGE_EXPORT_DIRECTORY*>(image.data() + dir.VirtualAddress);
    if (!exp->NumberOfNames || !exp->AddressOfNames || !exp->AddressOfNameOrdinals)
        return 0;

    auto* names = reinterpret_cast<const std::uint32_t*>(image.data() + exp->AddressOfNames);
    auto* ordinals = reinterpret_cast<const std::uint16_t*>(image.data() + exp->AddressOfNameOrdinals);
    auto* functions = reinterpret_cast<const std::uint32_t*>(image.data() + exp->AddressOfFunctions);

    for (std::uint32_t i = 0; i < exp->NumberOfNames; ++i) {
        const std::uint64_t nameOff = exp->AddressOfNames + i * 4;
        const std::uint64_t fnOff = exp->AddressOfFunctions;
        if (nameOff + 4 > image.size() || fnOff + 4 > image.size()) return 0;

        const std::uint32_t nameRva = names[i];
        if (nameRva >= image.size()) continue;
        const char* nm = reinterpret_cast<const char*>(image.data() + nameRva);

        bool match = true;
        for (int k = 0; wanted[k]; ++k) {
            if (nm[k] != wanted[k]) { match = false; break; }
        }
        if (!match) continue;

        const std::uint16_t ord = ordinals[i];
        if (ord >= exp->NumberOfFunctions) return 0;
        return functions[ord];
    }
    return 0;
}

}

bool InstallCommandAngleHook(HANDLE proc, uintptr_t clientBase,
                             uintptr_t stubAddr, uintptr_t handlerAddr) {
    constexpr uintptr_t kSiteRva = 0xCF2F32;
    constexpr size_t kLen = 13;

    const uintptr_t site = clientBase + kSiteRva;
    uint8_t orig[kLen]{};
    SIZE_T got = 0;
    if (!ReadProcessMemory(proc, reinterpret_cast<void*>(site), orig, kLen, &got) || got != kLen) {
        std::wprintf(L"hook: cannot read site\n");
        return false;
    }
    if (orig[0] != 0x48 || orig[1] != 0x8B || orig[2] != 0x05 ||
        orig[11] != 0x74) {
        std::wprintf(L"hook: site bytes changed (game updated?)\n");
        return false;
    }

    const int32_t movDisp = *reinterpret_cast<int32_t*>(orig + 3);
    const uintptr_t ptrSlot = site + 7 + static_cast<uintptr_t>(static_cast<int64_t>(movDisp));
    const int8_t jeDisp = static_cast<int8_t>(orig[12]);
    const uintptr_t jeTarget = site + kLen + static_cast<uintptr_t>(static_cast<int64_t>(jeDisp));

    std::vector<uint8_t> s;
    auto emit = [&](std::initializer_list<uint8_t> bs) { s.insert(s.end(), bs); };
    auto u64 = [&](uint64_t v) {
        for (int i = 0; i < 8; ++i) s.push_back(static_cast<uint8_t>(v >> (8 * i)));
    };
    auto mov_rax = [&](uint64_t v) { emit({0x48, 0xB8}); u64(v); };

    emit({0x48, 0x83, 0xEC, 0x68});
    for (int i = 0; i < 6; ++i) {
        emit({0xF3, 0x0F, 0x7F, 0x44, 0x24, static_cast<uint8_t>(i * 16)});
    }

    emit({0x50, 0x51, 0x52, 0x41, 0x50, 0x41, 0x51, 0x41, 0x52, 0x41, 0x53});
    emit({0x48, 0x8B, 0x4C, 0x24, 0x28});
    emit({0x48, 0x89, 0xFA});
    mov_rax(handlerAddr);
    emit({0xFF, 0xD0});
    emit({0x41, 0x5B, 0x41, 0x5A, 0x41, 0x59, 0x41, 0x58, 0x5A, 0x59, 0x58});
    for (int i = 0; i < 6; ++i) {
        emit({0xF3, 0x0F, 0x6F, 0x44, 0x24, static_cast<uint8_t>(i * 16)});
    }
    emit({0x48, 0x83, 0xC4, 0x68});
    mov_rax(ptrSlot);
    emit({0x48, 0x8B, 0x00});
    emit({0x80, 0x78, 0x58, 0x00});

    emit({0x75, 0x0C});
    mov_rax(jeTarget);
    emit({0xFF, 0xE0});
    mov_rax(site + kLen);
    emit({0xFF, 0xE0});

    if (s.size() > 256) {
        std::wprintf(L"hook: stub too large (%zu)\n", s.size());
        return false;
    }
    if (!WriteProcessMemory(proc, reinterpret_cast<void*>(stubAddr), s.data(), s.size(), nullptr)) {
        std::wprintf(L"hook: cannot write stub: %lu\n", GetLastError());
        return false;
    }

    uint8_t patch[kLen]{};
    size_t n = 0;
    patch[n++] = 0x48; patch[n++] = 0xB8;
    for (int i = 0; i < 8; ++i) patch[n++] = static_cast<uint8_t>(stubAddr >> (8 * i));
    patch[n++] = 0xFF; patch[n++] = 0xE0;
    while (n < kLen) patch[n++] = 0x90;

    SYSTEM_INFO si{};
    GetSystemInfo(&si);
    const uintptr_t page = site & ~(static_cast<uintptr_t>(si.dwPageSize) - 1);
    DWORD oldProt = 0, tmpProt = 0;
    if (!VirtualProtectEx(proc, reinterpret_cast<void*>(page), si.dwPageSize,
                          PAGE_EXECUTE_READWRITE, &oldProt)) {
        std::wprintf(L"hook: VirtualProtectEx failed: %lu\n", GetLastError());
        return false;
    }
    const bool ok = WriteProcessMemory(proc, reinterpret_cast<void*>(site), patch, kLen, nullptr) != FALSE;
    VirtualProtectEx(proc, reinterpret_cast<void*>(page), si.dwPageSize, oldProt, &tmpProt);

    std::wprintf(L"hook: 0x%llX -> stub 0x%llX (%s)\n",
                 static_cast<unsigned long long>(site),
                 static_cast<unsigned long long>(stubAddr),
                 ok ? L"installed" : L"write failed");
    return ok;
}

bool RegisterExceptionTable(HANDLE proc, const IMAGE_NT_HEADERS64& nt,
                            uintptr_t remoteBase) {
    const IMAGE_DATA_DIRECTORY& dir =
        nt.OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXCEPTION];
    if (!dir.VirtualAddress || !dir.Size) return false;

    const DWORD count = dir.Size / static_cast<DWORD>(sizeof(IMAGE_RUNTIME_FUNCTION_ENTRY));
    if (!count || count > 0x100000) return false;

    HMODULE localNtdll = GetModuleHandleW(L"ntdll.dll");
    if (!localNtdll) return false;
    const uintptr_t addTable = reinterpret_cast<uintptr_t>(
        GetProcAddress(localNtdll, "RtlAddFunctionTable"));
    if (!addTable) return false;

    uint8_t localSig[4]{}, remoteSig[4]{};
    std::memcpy(localSig, localNtdll, sizeof(localSig));
    SIZE_T got = 0;
    if (!ReadProcessMemory(proc, localNtdll, remoteSig, sizeof(remoteSig), &got) ||
        got != sizeof(remoteSig) || std::memcmp(localSig, remoteSig, sizeof(localSig)) != 0)
        return false;

    const uintptr_t pdata = remoteBase + dir.VirtualAddress;

    std::vector<uint8_t> thunk;
    auto emit = [&](std::initializer_list<uint8_t> bs) { thunk.insert(thunk.end(), bs); };
    auto u64 = [&](uint64_t v) {
        for (int i = 0; i < 8; ++i) thunk.push_back(static_cast<uint8_t>(v >> (8 * i)));
    };

    emit({0x48, 0x83, 0xEC, 0x28});
    emit({0x48, 0xB9}); u64(pdata);
    emit({0x48, 0xBA}); u64(count);
    emit({0x49, 0xB8}); u64(remoteBase);
    emit({0x48, 0xB8}); u64(addTable);
    emit({0xFF, 0xD0});
    emit({0x48, 0x83, 0xC4, 0x28});
    emit({0xC3});

    void* code = VirtualAllocEx(proc, nullptr, thunk.size(), MEM_COMMIT | MEM_RESERVE,
                                PAGE_EXECUTE_READWRITE);
    if (!code) return false;
    if (!WriteProcessMemory(proc, code, thunk.data(), thunk.size(), nullptr)) {
        VirtualFreeEx(proc, code, 0, MEM_RELEASE);
        return false;
    }
    HANDLE thread = CreateRemoteThread(proc, nullptr, 0,
        reinterpret_cast<LPTHREAD_START_ROUTINE>(code), nullptr, 0, nullptr);
    if (!thread) {
        VirtualFreeEx(proc, code, 0, MEM_RELEASE);
        return false;
    }
    HideThread(thread);
    WaitForSingleObject(thread, 5000);
    DWORD exitCode = 0;
    GetExitCodeThread(thread, &exitCode);
    CloseHandle(thread);
    VirtualFreeEx(proc, code, 0, MEM_RELEASE);

    std::wprintf(L"seh: pdata 0x%llX entries %u -> %s\n",
                 static_cast<unsigned long long>(pdata), count,
                 exitCode ? L"registered" : L"refused");
    return exitCode != 0;
}

int wmain(int argc, wchar_t** argv) {
    if (argc != 3) {
        std::wprintf(L"usage: mapper.exe <pid|process-name> <dll-path>\n");
        return 1;
    }

    DWORD pid = iswdigit(argv[1][0]) ? static_cast<DWORD>(_wtoi(argv[1]))
                                     : FindProcessId(argv[1]);
    if (!pid) {
        std::wprintf(L"target not found\n");
        return 1;
    }

    std::vector<std::uint8_t> file;
    if (!ReadFileBytes(argv[2], file)) {
        std::wprintf(L"cannot read dll\n");
        return 1;
    }

    PeInfo pe;
    if (!ParsePe(file, pe)) {
        std::wprintf(L"not a 64-bit DLL\n");
        return 1;
    }
    std::wprintf(L"image base 0x%llX size 0x%X entry 0x%X\n",
                 static_cast<unsigned long long>(pe.imageBase), pe.sizeOfImage, pe.entryPoint);

    EnableDebugPrivilege();

    HANDLE proc = OpenProcess(PROCESS_VM_READ | PROCESS_VM_WRITE | PROCESS_VM_OPERATION |
                              PROCESS_CREATE_THREAD | PROCESS_QUERY_INFORMATION,
                              FALSE, pid);
    if (!proc) {
        std::wprintf(L"OpenProcess failed: %lu\n", GetLastError());
        return 1;
    }

    void* remote = VirtualAllocEx(proc, reinterpret_cast<void*>(pe.imageBase),
                                  pe.sizeOfImage, MEM_COMMIT | MEM_RESERVE,
                                  PAGE_EXECUTE_READWRITE);
    if (!remote) {
        remote = VirtualAllocEx(proc, nullptr, pe.sizeOfImage, MEM_COMMIT | MEM_RESERVE,
                                PAGE_EXECUTE_READWRITE);
    }
    if (!remote) {
        std::wprintf(L"VirtualAllocEx failed: %lu\n", GetLastError());
        CloseHandle(proc);
        return 1;
    }

    const auto remoteBase = reinterpret_cast<std::uint64_t>(remote);
    const auto delta = remoteBase - pe.imageBase;
    std::wprintf(L"mapped at 0x%llX (delta 0x%llX)\n",
                 static_cast<unsigned long long>(remoteBase),
                 static_cast<unsigned long long>(delta));

    std::vector<std::uint8_t> image(pe.sizeOfImage, 0);
    memcpy(image.data(), file.data(), pe.sizeOfHeaders);

    auto* dos = reinterpret_cast<IMAGE_DOS_HEADER*>(file.data());
    auto* nt = reinterpret_cast<IMAGE_NT_HEADERS64*>(file.data() + dos->e_lfanew);
    auto* section = IMAGE_FIRST_SECTION(nt);
    for (WORD i = 0; i < nt->FileHeader.NumberOfSections; ++i, ++section) {
        if (!section->SizeOfRawData) continue;
        if (static_cast<std::uint64_t>(section->VirtualAddress) + section->SizeOfRawData > image.size())
            continue;
        if (static_cast<std::uint64_t>(section->PointerToRawData) + section->SizeOfRawData > file.size())
            continue;
        memcpy(image.data() + section->VirtualAddress, file.data() + section->PointerToRawData,
               section->SizeOfRawData);
    }

    ApplyRelocations(image, delta);

    if (!ResolveImports(image, pe.imports.VirtualAddress, proc, pid)) {
        std::wprintf(L"import resolution failed\n");
        VirtualFreeEx(proc, remote, 0, MEM_RELEASE);
        CloseHandle(proc);
        return 1;
    }

    if (!WriteProcessMemory(proc, remote, image.data(), image.size(), nullptr)) {
        std::wprintf(L"WriteProcessMemory failed: %lu\n", GetLastError());
        VirtualFreeEx(proc, remote, 0, MEM_RELEASE);
        CloseHandle(proc);
        return 1;
    }

    RegisterExceptionTable(proc, *nt, remoteBase);

    uintptr_t hookSite = 0, hookStub = 0, hookHandler = 0;

    {
        const std::uint32_t stubRva = FindExport(image, "g_stubSpace");
        const std::uint32_t handlerRva = FindExport(image, "HookHandler");
        const uintptr_t clientBase = FindModuleBase(pid, L"client.dll");
        std::wprintf(L"hook exports: stub=0x%X handler=0x%X client=0x%llX\n",
                     stubRva, handlerRva, static_cast<unsigned long long>(clientBase));
        if (clientBase && stubRva && handlerRva) {
            hookSite = clientBase + 0xCF2F32;
            hookStub = remoteBase + stubRva;
            hookHandler = remoteBase + handlerRva;
            InstallCommandAngleHook(proc, hookSite - 0xCF2F32, hookStub, hookHandler);
        } else {
            std::wprintf(L"hook: not installed (missing export or client.dll)\n");
        }
    }

    const std::uint32_t startRva = FindExport(image, "Start");
    if (!startRva) {
        std::wprintf(L"export Start not found\n");
        VirtualFreeEx(proc, remote, 0, MEM_RELEASE);
        CloseHandle(proc);
        return 1;
    }

    struct StartParams {
        std::uint64_t moduleBase;
        wchar_t       iniPath[MAX_PATH];
        volatile LONG stage;
        DWORD         iniLen;
        char          iniData[4096];
        std::uint64_t hookSite;
        std::uint64_t hookStub;
        std::uint64_t hookHandler;
        volatile LONG hookReady;
    };

    StartParams params{};
    params.moduleBase = remoteBase;
    params.hookSite = hookSite;
    params.hookStub = hookStub;
    params.hookHandler = hookHandler;
    {
        const wchar_t* dllPath = argv[2];
        int slash = -1;
        for (int i = 0; dllPath[i]; ++i) {
            if (dllPath[i] == L'\\' || dllPath[i] == L'/') slash = i;
        }
        int i = 0;
        if (slash >= 0) {
            while (i <= slash && i < MAX_PATH - 1) { params.iniPath[i] = dllPath[i]; ++i; }
        }
        const wchar_t suffix[] = L"cs2menu.json";
        for (int k = 0; suffix[k] && i < MAX_PATH - 1; ++k) params.iniPath[i++] = suffix[k];
        params.iniPath[i] = L'\0';
    }
    std::wprintf(L"config: %ls\n", params.iniPath);

    {
        std::vector<std::uint8_t> ini;
        if (ReadFileBytes(params.iniPath, ini) && !ini.empty()) {
            std::size_t n = ini.size() < sizeof(params.iniData) - 1
                                ? ini.size() : sizeof(params.iniData) - 1;
            memcpy(params.iniData, ini.data(), n);
            params.iniData[n] = '\0';
            params.iniLen = static_cast<DWORD>(n);
            std::wprintf(L"config bytes shipped: %u\n", params.iniLen);
        } else {
            std::wprintf(L"config unreadable, module will try the path\n");
        }
    }

    void* paramsRemote = VirtualAllocEx(proc, nullptr, sizeof(params), MEM_COMMIT | MEM_RESERVE,
                                        PAGE_READWRITE);
    if (!paramsRemote) {
        std::wprintf(L"params alloc failed: %lu\n", GetLastError());
        VirtualFreeEx(proc, remote, 0, MEM_RELEASE);
        CloseHandle(proc);
        return 1;
    }
    WriteProcessMemory(proc, paramsRemote, &params, sizeof(params), nullptr);

    std::wprintf(L"export Start rva=0x%X -> 0x%llX\n", startRva,
                 static_cast<unsigned long long>(remoteBase + startRva));

    BYTE stub[64]{};
    size_t n = 0;
    const std::uint64_t paramsAddr = reinterpret_cast<std::uint64_t>(paramsRemote);

    stub[n++] = 0x48; stub[n++] = 0xB8;
    for (int i = 0; i < 8; ++i) stub[n++] = static_cast<BYTE>((paramsAddr >> (8 * i)) & 0xFF);
    stub[n++] = 0xC7; stub[n++] = 0x80;
    stub[n++] = 0x10; stub[n++] = 0x02; stub[n++] = 0x00; stub[n++] = 0x00;
    stub[n++] = 0x63; stub[n++] = 0x00; stub[n++] = 0x00; stub[n++] = 0x00;

    stub[n++] = 0x48; stub[n++] = 0xB9;
    for (int i = 0; i < 8; ++i) stub[n++] = static_cast<BYTE>((paramsAddr >> (8 * i)) & 0xFF);
    stub[n++] = 0x48; stub[n++] = 0xB8;
    const std::uint64_t startAddr = remoteBase + startRva;
    for (int i = 0; i < 8; ++i) stub[n++] = static_cast<BYTE>((startAddr >> (8 * i)) & 0xFF);
    stub[n++] = 0xFF; stub[n++] = 0xD0;
    stub[n++] = 0xC3;

    void* stubRemote = VirtualAllocEx(proc, nullptr, sizeof(stub), MEM_COMMIT | MEM_RESERVE,
                                      PAGE_EXECUTE_READWRITE);
    if (!stubRemote) {
        std::wprintf(L"stub alloc failed: %lu\n", GetLastError());
        VirtualFreeEx(proc, remote, 0, MEM_RELEASE);
        CloseHandle(proc);
        return 1;
    }
    WriteProcessMemory(proc, stubRemote, stub, n, nullptr);

    HANDLE thread = CreateRemoteThread(
        proc, nullptr, 0,
        reinterpret_cast<LPTHREAD_START_ROUTINE>(stubRemote), nullptr, 0, nullptr);
    if (!thread) {
        std::wprintf(L"CreateRemoteThread failed: %lu\n", GetLastError());
        VirtualFreeEx(proc, stubRemote, 0, MEM_RELEASE);
        VirtualFreeEx(proc, remote, 0, MEM_RELEASE);
        CloseHandle(proc);
        return 1;
    }

    HideThread(thread);

    const DWORD wait = WaitForSingleObject(thread, 5000);
    DWORD exitCode = 0;
    GetExitCodeThread(thread, &exitCode);

    StartParams after{};
    SIZE_T got = 0;
    ReadProcessMemory(proc, paramsRemote, &after, sizeof(after), &got);

    std::wprintf(L"thread wait=%lu exit=%lu stage=%ld hook=%ld\n",
                 wait, exitCode, after.stage, after.hookReady);
    if (exitCode == STILL_ACTIVE) {
        std::wprintf(L"  entry is blocked at stage %ld\n", after.stage);
    }

    CloseHandle(thread);
    VirtualFreeEx(proc, stubRemote, 0, MEM_RELEASE);
    CloseHandle(proc);
    return exitCode ? 0 : 1;
}

#include "config.h"

#include <cstdio>
#include <cstring>

volatile LONG* g_stageSink = nullptr;

#define CFG_STAGE(x) do { if (g_stageSink) *g_stageSink = (x); } while (0)

namespace {

Config  g_cfg{};
wchar_t g_path[MAX_PATH]{};
bool    g_pathSet = false;

void Clamp() {
    if (g_cfg.aim.fov < 0.5f)   g_cfg.aim.fov = 0.5f;
    if (g_cfg.aim.fov > 180.0f) g_cfg.aim.fov = 180.0f;
    if (g_cfg.aim.smooth < 0.0f)   g_cfg.aim.smooth = 0.0f;
    if (g_cfg.aim.smooth > 100.0f) g_cfg.aim.smooth = 100.0f;
    if (g_cfg.aim.bone < 0)  g_cfg.aim.bone = 0;
    if (g_cfg.aim.bone > 22) g_cfg.aim.bone = 22;
    if (g_cfg.aim.fireDelay < 0.0f) g_cfg.aim.fireDelay = 0.0f;
    if (g_cfg.aim.fireDelay > 0.5f) g_cfg.aim.fireDelay = 0.5f;
}

const char* SkipWs(const char* p) {
    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') ++p;
    return p;
}

const char* FindKey(const char* json, const char* key) {
    char pat[80];
    const int n = std::snprintf(pat, sizeof(pat), "\"%s\"", key);
    if (n <= 0 || n >= static_cast<int>(sizeof(pat))) return nullptr;

    const char* p = json;
    while ((p = std::strstr(p, pat)) != nullptr) {
        const char* q = SkipWs(p + n);
        if (*q == ':') return SkipWs(q + 1);
        p += n;
    }
    return nullptr;
}

float ParseFloat(const char* p) {
    if (!p) return 0.0f;
    bool neg = false;
    if (*p == '-') { neg = true; ++p; }
    else if (*p == '+') { ++p; }

    double v = 0.0;
    while (*p >= '0' && *p <= '9') { v = v * 10.0 + (*p - '0'); ++p; }
    if (*p == '.') {
        ++p;
        double scale = 0.1;
        while (*p >= '0' && *p <= '9') { v += (*p - '0') * scale; scale *= 0.1; ++p; }
    }
    return static_cast<float>(neg ? -v : v);
}

int ParseInt(const char* p) {
    if (!p) return 0;
    bool neg = false;
    if (*p == '-') { neg = true; ++p; }
    int v = 0;
    while (*p >= '0' && *p <= '9') { v = v * 10 + (*p - '0'); ++p; }
    return neg ? -v : v;
}

bool ParseBool(const char* p) {
    return p && (*p == 't' || *p == 'T' || *p == '1');
}

void LoadFromText(const char* json) {
    if (!json) return;

    g_cfg.aim.enabled   = ParseBool(FindKey(json, "aim.enabled"));
    g_cfg.aim.key       = ParseInt(FindKey(json, "aim.key"));
    g_cfg.aim.hold      = ParseBool(FindKey(json, "aim.hold"));
    g_cfg.aim.fov       = ParseFloat(FindKey(json, "aim.fov"));
    g_cfg.aim.smooth    = ParseFloat(FindKey(json, "aim.smooth"));
    g_cfg.aim.bone      = ParseInt(FindKey(json, "aim.bone"));
    g_cfg.aim.teamCheck = ParseBool(FindKey(json, "aim.teamCheck"));
    g_cfg.aim.noRecoil  = ParseBool(FindKey(json, "aim.noRecoil"));

    if (const char* rcs = FindKey(json, "aim.rcs")) g_cfg.aim.rcs = ParseBool(rcs);

    g_cfg.aim.autoFire  = ParseBool(FindKey(json, "aim.autoFire"));
    g_cfg.aim.fireDelay = ParseFloat(FindKey(json, "aim.fireDelay"));

    Clamp();
}

bool ReadWholeFile(const wchar_t* path, char* buf, size_t cap, size_t& outLen) {
    outLen = 0;
    HANDLE f = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                           FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) return false;

    DWORD got = 0;
    const BOOL ok = ReadFile(f, buf, static_cast<DWORD>(cap - 1), &got, nullptr);
    CloseHandle(f);
    if (!ok) return false;

    buf[got] = '\0';
    outLen = got;
    return true;
}

}

Config& Cfg() { return g_cfg; }

const wchar_t* ConfigPath() { return g_path; }

void ConfigSetPath(const wchar_t* path) {
    if (!path) return;
    int i = 0;
    for (; path[i] && i < MAX_PATH - 1; ++i) g_path[i] = path[i];
    g_path[i] = L'\0';
    g_pathSet = true;
}

void ConfigSetStageSink(volatile LONG* sink) { g_stageSink = sink; }

void InitConfig(HMODULE self) {
    wchar_t path[MAX_PATH]{};
    const DWORD n = GetModuleFileNameW(self, path, MAX_PATH);
    if (n == 0 || n >= MAX_PATH) return;

    int slash = -1;
    for (int i = 0; path[i]; ++i) {
        if (path[i] == L'\\' || path[i] == L'/') slash = i;
    }

    wchar_t out[MAX_PATH]{};
    int i = 0;
    if (slash >= 0) {
        for (; i <= slash && i < MAX_PATH - 1; ++i) out[i] = path[i];
    }
    const wchar_t name[] = L"cs2menu.json";
    for (int k = 0; name[k] && i < MAX_PATH - 1; ++k) out[i++] = name[k];
    out[i] = L'\0';
    InitConfigFromPath(out);
}

void InitConfigFromPath(const wchar_t* path) {
    g_cfg = Config{};
    if (path) {
        int i = 0;
        for (; path[i] && i < MAX_PATH - 1; ++i) g_path[i] = path[i];
        g_path[i] = L'\0';
        g_pathSet = true;
    }

    CFG_STAGE(10);
    char buf[8192]{};
    size_t len = 0;
    if (ReadWholeFile(g_path, buf, sizeof(buf), len)) LoadFromText(buf);
    CFG_STAGE(11);
}

bool ConfigLoad() {
    if (!g_pathSet) return false;
    static char buf[8192];
    size_t len = 0;
    if (!ReadWholeFile(g_path, buf, sizeof(buf), len)) return false;
    LoadFromText(buf);
    return true;
}

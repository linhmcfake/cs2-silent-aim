#include <windows.h>

#include <cmath>
#include <cstdint>
#include <cstring>

#include "config.h"
#include "mem.h"
#include "offsets.h"
#include "sdk.h"

struct SteerState {
    volatile LONG  active;
    float          pitch;
    float          yaw;
    float          roll;
    std::uint32_t  reserved;
    volatile LONG  handlerCalls;
    volatile LONG  targets;
    volatile LONG  trigger;
    volatile LONG  entCount;
    float          userPitch;
    float          userYaw;
    std::uint32_t  pad;
    volatile LONG  recordWrites;
    volatile LONG  items;
    volatile LONG  bomb;
    volatile LONG  snapshots;
    volatile LONG  armed;
    volatile LONG  gate;
    float          punchPitch;
    float          punchYaw;
    volatile LONG  ffa;
    volatile LONG  ffaManual;
};

extern "C" __declspec(dllexport) SteerState    g_steer{};
extern "C" __declspec(dllexport) unsigned char g_stubSpace[256]{};

namespace {

volatile bool g_run = true;
HANDLE        g_thread = nullptr;
HMODULE       g_self = nullptr;

uintptr_t g_client = 0;
uintptr_t g_engine = 0;
uintptr_t g_entitySys = 0;

struct PawnEntry {
    uintptr_t ent = 0;
    char      name[24]{};
};

struct ItemEntry {
    uintptr_t ent = 0;
};

PawnEntry g_pawns[off::max_entities]{};
int       g_pawnCount = 0;
ItemEntry g_items[off::max_esp_items]{};
int       g_itemCount = 0;
uintptr_t g_bombEnt = 0;

struct RawEnt {
    uintptr_t ent = 0;
    uintptr_t ident = 0;
    char      name[32]{};
};
RawEnt g_raw[512]{};

uint64_t g_lastEnum = 0;
int      g_lastSignOn = -1;

bool     g_toggleDown = false;
bool     g_f8Down = false;
bool     g_aimLatched = false;
uint64_t g_autoDownUntil = 0;
uint64_t g_nextAutoShot = 0;

float g_smPitch = 0.0f;
float g_smYaw = 0.0f;

uint64_t NowMs() { return GetTickCount64(); }

bool NameStartsWith(const char* s, const char* prefix) {
    for (int i = 0; prefix[i]; ++i) {
        if (!s[i] || s[i] != prefix[i]) return false;
    }
    return true;
}

void CopyName(char (&dst)[24], const char* src) {
    int i = 0;
    for (; src && src[i] && i < 23; ++i) dst[i] = src[i];
    dst[i] = '\0';
}

int SignOnState() {
    if (!g_engine) return 0;
    const uintptr_t ngc = Mem::Read<uintptr_t>(g_engine + off::dwNetworkGameClient);
    if (!Mem::Plausible(ngc)) return 0;
    return Mem::Read<uint8_t>(ngc + off::net_signOnState);
}

uintptr_t EntityFromIndex(uintptr_t sys, int index) {
    if (!Mem::Plausible(sys) || index < 0) return 0;
    const uintptr_t chunk = Mem::Read<uintptr_t>(
        sys + off::entity_chunk_base + 8 * (index >> off::entity_chunk_shift));
    if (!Mem::Plausible(chunk)) return 0;

    const uintptr_t ident = chunk + off::entity_slot_ident +
                            off::entity_slot_stride * (index & off::entity_slot_mask);
    const uintptr_t ent = Mem::Read<uintptr_t>(ident + off::identity_entity);
    if (!Mem::Plausible(ent)) return 0;
    if (Mem::Read<uintptr_t>(ent + off::instance_identity) != ident) return 0;
    return ent;
}

uintptr_t LocalPawn() {
    const uintptr_t pawn = Mem::Read<uintptr_t>(g_client + off::dwLocalPlayerPawn);
    if (Mem::Plausible(pawn)) return pawn;

    const uintptr_t ctl = Mem::Read<uintptr_t>(g_client + off::dwLocalPlayerController);
    if (!Mem::Plausible(ctl)) return 0;
    const uint32_t handle = Mem::Read<uint32_t>(ctl + off::m_hPlayerPawn);
    const uintptr_t sys = Mem::Read<uintptr_t>(g_client + off::dwEntityList);
    return EntityFromIndex(sys, static_cast<int>(handle & 0x7FFF));
}

void ReadDesignerName(uintptr_t ident, char* out, int cap) {
    out[0] = '\0';
    const uintptr_t sym = Mem::Read<uintptr_t>(ident + off::identity_designer);
    if (!Mem::Plausible(sym)) return;

    char buf[64]{};
    if (!Mem::ReadRaw(sym, buf, sizeof(buf) - 1)) return;
    buf[sizeof(buf) - 1] = '\0';

    int i = 0;
    for (; buf[i] && i < cap - 1; ++i) out[i] = buf[i];
    out[i] = '\0';
}

void RefreshEntities() {
    g_entitySys = Mem::Read<uintptr_t>(g_client + off::dwEntityList);
    g_pawnCount = 0;
    g_itemCount = 0;
    g_bombEnt = 0;
    if (!Mem::Plausible(g_entitySys)) {
        InterlockedExchange(&g_steer.entCount, 0);
        return;
    }

    static std::uint8_t buf[off::entity_slot_stride * 512];
    int rawCount = 0;

    for (int c = 0; c < off::entity_chunk_count && rawCount < 512; ++c) {
        const uintptr_t chunk = Mem::Read<uintptr_t>(
            g_entitySys + off::entity_chunk_base + 8 * c);
        if (!Mem::Plausible(chunk)) continue;

        const uintptr_t base = chunk + off::entity_slot_ident;
        if (!Mem::RangeReadable(base, sizeof(buf))) continue;
        if (!Mem::ReadRaw(base, buf, sizeof(buf))) continue;

        for (int s = 0; s < 512 && rawCount < 512; ++s) {
            const uintptr_t ent = *reinterpret_cast<uintptr_t*>(buf + s * off::entity_slot_stride);
            if (!Mem::Plausible(ent)) continue;

            const uintptr_t ident = base + s * off::entity_slot_stride;
            if (Mem::Read<uintptr_t>(ent + off::instance_identity) != ident) continue;

            RawEnt& r = g_raw[rawCount];
            r.ent = ent;
            r.ident = ident;
            ReadDesignerName(ident, r.name, sizeof(r.name));
            if (!r.name[0]) continue;
            ++rawCount;
        }
    }

    struct CtlName { uintptr_t pawn; char name[24]; };
    CtlName ctl[off::max_esp_players]{};
    int ctlCount = 0;

    for (int i = 0; i < rawCount && ctlCount < off::max_esp_players; ++i) {
        const RawEnt& r = g_raw[i];
        if (std::strcmp(r.name, "cs_player_controller") != 0) continue;

        const uint32_t handle = Mem::Read<uint32_t>(r.ent + off::m_hPlayerPawn);
        if (handle == 0xFFFFFFFF) continue;
        const uintptr_t pawn = EntityFromIndex(g_entitySys, static_cast<int>(handle & 0x7FFF));
        if (!Mem::Plausible(pawn)) continue;

        const uintptr_t str = Mem::Read<uintptr_t>(r.ent + off::m_sSanitizedPlayerName);
        char name[24]{};
        if (Mem::Plausible(str)) {
            char tmp[24]{};
            if (Mem::ReadRaw(str, tmp, sizeof(tmp) - 1)) CopyName(name, tmp);
        }
        if (!name[0]) continue;

        ctl[ctlCount].pawn = pawn;
        CopyName(ctl[ctlCount].name, name);
        ++ctlCount;
    }

    for (int i = 0; i < rawCount; ++i) {
        const RawEnt& r = g_raw[i];

        if (std::strcmp(r.name, "planted_c4") == 0) {
            g_bombEnt = r.ent;
            continue;
        }

        if (NameStartsWith(r.name, "weapon_")) {
            if (g_itemCount < off::max_esp_items) {
                const uint32_t owner = Mem::Read<uint32_t>(r.ent + off::m_hOwnerEntity);
                if (owner == 0xFFFFFFFF) {
                    g_items[g_itemCount].ent = r.ent;
                    ++g_itemCount;
                }
            }
            continue;
        }

        if (g_pawnCount >= off::max_entities) continue;
        const int hp = Mem::Read<int>(r.ent + off::m_iHealth);
        if (hp <= 0 || hp > 200) continue;
        const uint8_t team = Mem::Read<uint8_t>(r.ent + off::m_iTeamNum);
        if (team != 2 && team != 3) continue;
        const uintptr_t node = Mem::Read<uintptr_t>(r.ent + off::m_pGameSceneNode);
        if (!Mem::Plausible(node)) continue;

        PawnEntry& p = g_pawns[g_pawnCount];
        p.ent = r.ent;
        p.name[0] = '\0';
        for (int k = 0; k < ctlCount; ++k) {
            if (ctl[k].pawn == r.ent) { CopyName(p.name, ctl[k].name); break; }
        }
        ++g_pawnCount;
    }

    InterlockedExchange(&g_steer.entCount, g_pawnCount);
    InterlockedExchange(&g_steer.items, g_itemCount);
    InterlockedExchange(&g_steer.bomb, g_bombEnt ? 1 : 0);
}

struct AimTarget {
    uintptr_t ent = 0;
    Vector    point{};
    QAngle    angle{};
    float     cone = 1e9f;
};

bool AimPoint(uintptr_t node, int bone, Vector& out) {
    const uintptr_t bones = Mem::Read<uintptr_t>(node + off::m_modelState + off::boneArray_ptr);
    if (Mem::Plausible(bones)) {
        Vector b{};
        if (Mem::ReadRaw(bones + static_cast<uintptr_t>(bone) * off::BONE_STRIDE, &b, sizeof(b)) &&
            IsFinite(b) && (b.x != 0.0f || b.y != 0.0f || b.z != 0.0f)) {
            out = b;
            return true;
        }
    }

    Vector origin{};
    if (Mem::ReadRaw(node + off::m_vecAbsOrigin, &origin, sizeof(origin)) && IsFinite(origin)) {
        out = { origin.x, origin.y, origin.z + 64.0f };
        return true;
    }
    return false;
}

volatile LONG g_ffaState = -1;
volatile LONG g_ffaManual = -1;

bool FindConVarInt(const char* name, int& out) {
    const size_t nameLen = std::strlen(name);

    uintptr_t nameAddr = 0;
    uintptr_t addr = 0x10000;
    for (int region = 0; region < 200000 && !nameAddr; ++region) {
        MEMORY_BASIC_INFORMATION mbi{};
        if (!VirtualQuery(reinterpret_cast<const void*>(addr), &mbi, sizeof(mbi))) break;
        const uintptr_t base = reinterpret_cast<uintptr_t>(mbi.BaseAddress);
        const uintptr_t size = mbi.RegionSize;
        if (size == 0 || base < addr) break;
        if (mbi.State == MEM_COMMIT && mbi.Protect != PAGE_NOACCESS &&
            !(mbi.Protect & PAGE_GUARD)) {
            const char* p = reinterpret_cast<const char*>(base);
            const size_t span = size > 0x400000 ? 0x400000 : static_cast<size_t>(size);
            for (size_t i = 0; i + nameLen < span; ++i) {
                if (p[i] == name[0] && p[i + nameLen] == '\0' &&
                    std::memcmp(p + i, name, nameLen) == 0) {
                    nameAddr = base + i;
                    break;
                }
            }
        }
        addr = base + size;
    }
    if (!nameAddr) return false;

    addr = 0x10000;
    for (int region = 0; region < 200000; ++region) {
        MEMORY_BASIC_INFORMATION mbi{};
        if (!VirtualQuery(reinterpret_cast<const void*>(addr), &mbi, sizeof(mbi))) break;
        const uintptr_t base = reinterpret_cast<uintptr_t>(mbi.BaseAddress);
        const uintptr_t size = mbi.RegionSize;
        if (size == 0 || base < addr) break;
        if (mbi.State == MEM_COMMIT && mbi.Protect != PAGE_NOACCESS &&
            !(mbi.Protect & PAGE_GUARD) && mbi.Type == MEM_PRIVATE) {
            const uintptr_t* p = reinterpret_cast<const uintptr_t*>(base);
            const size_t words = (size > 0x400000 ? 0x400000 : static_cast<size_t>(size)) / 8;
            for (size_t i = 0; i < words; ++i) {
                if (p[i] == nameAddr) {
                    const uintptr_t convar = base + i * 8;
                    int value = 0;
                    if (Mem::ReadRaw(convar + 0x58, &value, sizeof(value))) {
                        if (value >= -100 && value <= 100000) { out = value; return true; }
                    }
                }
            }
        }
        addr = base + size;
    }
    return false;
}

bool IsFreeForAll() {
    const LONG manual = InterlockedCompareExchange(&g_ffaManual, -1, -1);
    if (manual >= 0) return manual != 0;

    const LONG cached = InterlockedCompareExchange(&g_ffaState, -1, -1);
    if (cached >= 0) return cached != 0;

    volatile static LONG tried = 0;
    if (InterlockedCompareExchange(&tried, 1, 0) != 0) return false;

    int gt = -1, gm = -1;
    const bool haveGt = FindConVarInt("game_type", gt);
    const bool haveGm = FindConVarInt("game_mode", gm);

    bool ffa = false;
    if (haveGt && haveGm) {
        ffa = (gt == 1 && gm == 2) || (gt == 2 && gm == 0);
        InterlockedExchange(&g_ffaState, ffa ? 1 : 0);
    }
    return ffa;
}

void ClearModeCache() { InterlockedExchange(&g_ffaState, -1); }

AimTarget PickTarget(uintptr_t localPawn, const Vector& eye, const QAngle& view, float fovDeg) {
    AimTarget best;
    const int myTeam = Mem::Read<uint8_t>(localPawn + off::m_iTeamNum);
    const int bone = Cfg().aim.bone;
    const bool teamCheck = Cfg().aim.teamCheck && !IsFreeForAll();

    for (int i = 0; i < g_pawnCount; ++i) {
        const uintptr_t ent = g_pawns[i].ent;
        if (!ent || ent == localPawn) continue;

        const int hp = Mem::Read<int>(ent + off::m_iHealth);
        if (hp <= 0 || hp > 200) continue;
        if (Mem::Read<uint8_t>(ent + off::m_lifeState) != 0) continue;
        if (teamCheck && Mem::Read<uint8_t>(ent + off::m_iTeamNum) == static_cast<uint8_t>(myTeam))
            continue;

        const uintptr_t node = Mem::Read<uintptr_t>(ent + off::m_pGameSceneNode);
        if (!Mem::Plausible(node)) continue;
        if (Mem::Read<uint8_t>(node + off::m_bDormant)) continue;

        Vector point{};
        if (!AimPoint(node, bone, point)) continue;

        const QAngle aim = CalcAngle(eye, point);
        const float cone = AngleDelta(view, aim);
        if (cone > fovDeg) continue;

        if (cone < best.cone) {
            best.cone = cone;
            best.ent = ent;
            best.point = point;
            best.angle = aim;
        }
    }
    return best;
}

union AimPack {
    unsigned long long u;
    struct { float pitch, yaw; } f;
};

volatile unsigned long long g_planPack = 0;
volatile LONG g_planStamp = 0;
volatile LONG g_planValid = 0;

volatile LONG g_gateKey  = 0x01;
volatile LONG g_gateHold = 1;
volatile LONG g_gateAuto = 0;
volatile LONG g_gateRcs  = 1;

void PublishPlan(float pitch, float yaw) {
    AimPack p{};
    p.f.pitch = pitch;
    p.f.yaw = yaw;
    g_planPack = p.u;
    InterlockedExchange(&g_planStamp, static_cast<LONG>(GetTickCount()));
    InterlockedExchange(&g_planValid, 1);

    g_steer.pitch = pitch;
    g_steer.yaw = yaw;
    InterlockedExchange(&g_steer.active, 1);
}

void ClearPlan() {
    InterlockedExchange(&g_planValid, 0);
    InterlockedExchange(&g_steer.active, 0);
}

bool AimKeyDown(int vk) {
    return (GetAsyncKeyState(vk) & 0x8000) != 0;
}

struct PunchHistory {
    std::int32_t  size;
    std::int32_t  padding;
    std::uintptr_t data;
    std::int32_t  capacity;
    std::uint32_t flags;
};
static_assert(sizeof(PunchHistory) == 24);

bool ReadPunchTrack(uintptr_t services, uintptr_t baseOffset, uintptr_t vecOffset,
                    float& pitch, float& yaw) {
    PunchHistory h{};
    if (!Mem::ReadRaw(services + vecOffset, &h, sizeof(h))) return false;

    QAngle a{};
    if (h.size > 0 && h.size <= 4096 && h.capacity >= h.size && h.capacity <= 8192 &&
        Mem::Plausible(h.data)) {
        const uintptr_t tail = h.data + static_cast<uintptr_t>(h.size - 1) * sizeof(QAngle);
        if (!Mem::ReadRaw(tail, &a, sizeof(a))) return false;
        QAngle again{};
        if (!Mem::ReadRaw(tail, &again, sizeof(again)) ||
            a.pitch != again.pitch || a.yaw != again.yaw || a.roll != again.roll)
            return false;
    } else {
        if (!Mem::ReadRaw(services + baseOffset, &a, sizeof(a))) return false;
    }

    if (!IsFinite(a.pitch) || !IsFinite(a.yaw)) return false;
    if (a.pitch > 45.0f || a.pitch < -45.0f || a.yaw > 45.0f || a.yaw < -45.0f) return false;
    pitch = a.pitch;
    yaw = a.yaw;
    return true;
}

QAngle ReadAimPunch(uintptr_t pawn) {
    QAngle punch{};

    const uintptr_t aps = Mem::Read<uintptr_t>(pawn + off::m_pAimPunchServices);
    if (!Mem::Plausible(aps)) return punch;

    float predPitch = 0.0f, predYaw = 0.0f;
    float flinchPitch = 0.0f, flinchYaw = 0.0f;
    if (!ReadPunchTrack(aps, off::aimpunch_predictable, off::aimpunch_pred_samples,
                        predPitch, predYaw))
        return QAngle{};
    if (!ReadPunchTrack(aps, off::aimpunch_unpredictable, off::aimpunch_unpred_samples,
                        flinchPitch, flinchYaw))
        return QAngle{};

    punch.pitch = (predPitch + flinchPitch) * 2.0f;
    punch.yaw   = (predYaw + flinchYaw) * 2.0f;

    if (!IsFinite(punch.pitch) || !IsFinite(punch.yaw)) return QAngle{};
    if (punch.pitch > 45.0f || punch.pitch < -45.0f ||
        punch.yaw > 45.0f || punch.yaw < -45.0f) {
        return QAngle{};
    }
    return punch;
}

bool GateOpen() {
    if (g_gateAuto) return true;
    if (g_gateHold) return AimKeyDown(static_cast<int>(g_gateKey));
    return g_aimLatched;
}

void AimTick() {
    Config& cfg = Cfg();

    const int son = SignOnState();
    if (son != g_lastSignOn) {
        g_lastSignOn = son;
        if (son != 6) {
            g_pawnCount = 0;
            g_itemCount = 0;
            g_bombEnt = 0;
            g_lastEnum = 0;
            g_aimLatched = false;
            ClearModeCache();
            ClearPlan();
        }
    }

    if (!cfg.aim.enabled || son != 6) {
        ClearPlan();
        InterlockedExchange(&g_steer.trigger, 0);
        return;
    }

    InterlockedExchange(&g_gateKey, cfg.aim.key);
    InterlockedExchange(&g_gateHold, cfg.aim.hold ? 1 : 0);
    InterlockedExchange(&g_gateAuto, cfg.aim.autoFire ? 1 : 0);
    InterlockedExchange(&g_gateRcs, cfg.aim.rcs ? 1 : 0);
    const LONG ffa = InterlockedCompareExchange(&g_ffaState, -1, -1);
    InterlockedExchange(&g_steer.ffa, ffa < 0 ? -1 : ffa);
    InterlockedExchange(&g_steer.ffaManual, InterlockedCompareExchange(&g_ffaManual, -1, -1));

    if (!cfg.aim.hold) {
        const bool down = AimKeyDown(cfg.aim.key);
        if (down && !g_toggleDown) g_aimLatched = !g_aimLatched;
        g_toggleDown = down;
    }

    {
        const bool f8 = AimKeyDown(VK_F8);
        if (f8 && !g_f8Down) {
            const LONG cur = InterlockedCompareExchange(&g_ffaManual, -1, -1);
            InterlockedExchange(&g_ffaManual, cur == 1 ? 0 : 1);
        }
        g_f8Down = f8;
    }

    const uint64_t now = NowMs();
    if (g_autoDownUntil && now >= g_autoDownUntil) {
        mouse_event(MOUSEEVENTF_LEFTUP, 0, 0, 0, 0);
        g_autoDownUntil = 0;
    }

    const uintptr_t pawn = LocalPawn();
    if (!Mem::Plausible(pawn)) { ClearPlan(); return; }
    if (Mem::Read<int>(pawn + off::m_iHealth) <= 0) { ClearPlan(); return; }
    if (Mem::Read<uint8_t>(pawn + off::m_lifeState) != 0) { ClearPlan(); return; }

    if (now - g_lastEnum > 250) {
        RefreshEntities();
        g_lastEnum = now;
    }
    if (g_pawnCount <= 0) { ClearPlan(); return; }

    const uintptr_t node = Mem::Read<uintptr_t>(pawn + off::m_pGameSceneNode);
    if (!Mem::Plausible(node)) { ClearPlan(); return; }

    Vector origin{};
    Vector viewOffset{};
    if (!Mem::ReadRaw(node + off::m_vecAbsOrigin, &origin, sizeof(origin))) { ClearPlan(); return; }
    if (!Mem::ReadRaw(pawn + off::m_vecViewOffset, &viewOffset, sizeof(viewOffset))) {
        ClearPlan();
        return;
    }
    if (!IsFinite(origin) || !IsFinite(viewOffset)) { ClearPlan(); return; }

    const Vector eye = origin + viewOffset;

    QAngle view{};
    if (!Mem::ReadRaw(g_client + off::dwViewAngles, &view, sizeof(view))) { ClearPlan(); return; }
    if (!IsFinite(view.pitch) || !IsFinite(view.yaw)) { ClearPlan(); return; }

    g_steer.userPitch = view.pitch;
    g_steer.userYaw = view.yaw;

    if (cfg.aim.noRecoil) {
        const uintptr_t camSvc = Mem::Read<uintptr_t>(pawn + off::m_pCameraServices);
        if (Mem::Plausible(camSvc)) {
            const Vector zero{};
            Mem::Write<Vector>(camSvc + off::m_vecViewPunch, zero);
        }
    }

    const AimTarget target = PickTarget(pawn, eye, view, cfg.aim.fov);
    if (!target.ent) {
        ClearPlan();
        InterlockedExchange(&g_steer.trigger, 0);
        return;
    }
    InterlockedIncrement(&g_steer.targets);

    if (cfg.aim.smooth <= 0.5f) {
        g_smPitch = target.angle.pitch;
        g_smYaw = target.angle.yaw;
    } else {
        float alpha = 1.0f - cfg.aim.smooth * 0.01f;
        if (alpha < 0.02f) alpha = 0.02f;
        g_smPitch += NormalizeAngle(target.angle.pitch - g_smPitch) * alpha;
        g_smYaw += NormalizeAngle(target.angle.yaw - g_smYaw) * alpha;
    }

    float outPitch = g_smPitch;
    float outYaw = g_smYaw;

    if (outPitch > 89.0f) outPitch = 89.0f;
    if (outPitch < -89.0f) outPitch = -89.0f;

    PublishPlan(outPitch, NormalizeAngle(outYaw));
    InterlockedExchange(&g_steer.trigger, GateOpen() ? 1 : 0);
    if (cfg.aim.autoFire && now >= g_nextAutoShot) {
        mouse_event(MOUSEEVENTF_LEFTDOWN, 0, 0, 0, 0);
        g_autoDownUntil = now + 30;
        g_nextAutoShot = now + static_cast<uint64_t>(cfg.aim.fireDelay * 1000.0f);
    }
}

DWORD WINAPI AimWorker(void*) {
    ConfigLoad();
    while (g_run) {
        __try {
            AimTick();
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            ClearPlan();
        }
        Sleep(4);
    }
    return 0;
}

}

extern "C" __declspec(dllexport) void HookHandler(void* step, void* cmd) {
    InterlockedIncrement(&g_steer.handlerCalls);

    if (!g_planValid) return;

    if (static_cast<DWORD>(GetTickCount() - static_cast<DWORD>(g_planStamp)) > 250u) {
        ClearPlan();
        return;
    }

    const bool open = GateOpen();
    InterlockedExchange(&g_steer.gate, open ? 1 : 0);
    if (!open) return;

    const uintptr_t cmdAddr = reinterpret_cast<uintptr_t>(cmd);
    if (cmdAddr < 0x10000ULL || cmdAddr > 0x7FFFFFFFFFFFULL) return;

    AimPack p{};
    p.u = g_planPack;
    if (!IsFinite(p.f.pitch) || !IsFinite(p.f.yaw)) return;

    if (g_gateRcs) {
        const QAngle punch = ReadAimPunch(LocalPawn());
        p.f.pitch -= punch.pitch;
        p.f.yaw   -= punch.yaw;
        g_steer.punchPitch = punch.pitch;
        g_steer.punchYaw   = punch.yaw;
    } else {
        g_steer.punchPitch = 0.0f;
        g_steer.punchYaw   = 0.0f;
    }

    if (p.f.pitch >  89.0f) p.f.pitch =  89.0f;
    if (p.f.pitch < -89.0f) p.f.pitch = -89.0f;
    float yaw = p.f.yaw;
    if (yaw > 180.0f) yaw -= 360.0f;
    else if (yaw < -180.0f) yaw += 360.0f;
    if (yaw > 180.0f) yaw = 180.0f;
    if (yaw < -180.0f) yaw = -180.0f;
    p.f.yaw = yaw;

    auto* angles = reinterpret_cast<float*>(cmdAddr + off::cmdAngleSource);
    angles[0] = p.f.pitch;
    angles[1] = p.f.yaw;

    const uintptr_t stepAddr = reinterpret_cast<uintptr_t>(step);
    if (stepAddr >= 0x10000ULL && stepAddr <= 0x7FFFFFFFFFFFULL && (stepAddr & 3) == 0) {
        *reinterpret_cast<float*>(stepAddr + off::cmdAnglePitch) = p.f.pitch;
        *reinterpret_cast<float*>(stepAddr + off::cmdAngleYaw) = p.f.yaw;
    }

    InterlockedIncrement(&g_steer.armed);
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

extern "C" __declspec(dllexport) DWORD WINAPI Start(void* param) {
    auto* p = static_cast<StartParams*>(param);

    if (p) {
        p->hookReady = 200;
        g_self = reinterpret_cast<HMODULE>(static_cast<uintptr_t>(p->moduleBase));
        p->hookReady = 201;
    }

    ConfigSetStageSink(p ? &p->stage : nullptr);
    if (p) {
        p->hookReady = 202;
        p->stage = 1;
        ConfigSetPath(p->iniPath);
    } else {
        InitConfig(g_self);
    }

    Mem::Init();
    if (p) p->stage = 2;

    g_client = Mem::ModuleBase(off::CLIENT_DLL);
    g_engine = Mem::ModuleBase(off::ENGINE_DLL);
    if (p) p->stage = 3;

    if (p) p->stage = 5;

    g_thread = CreateThread(nullptr, 0, AimWorker, nullptr, 0, nullptr);

    return 1;
}

BOOL APIENTRY DllMain(HMODULE module, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        g_self = module;
        DisableThreadLibraryCalls(module);
        Start(nullptr);
    }

    if (reason == DLL_PROCESS_DETACH) {
        g_run = false;
        if (g_thread) {
            WaitForSingleObject(g_thread, 1500);
            CloseHandle(g_thread);
            g_thread = nullptr;
        }
    }
    return TRUE;
}

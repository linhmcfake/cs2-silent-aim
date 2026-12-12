#pragma once

#include <cstdint>

namespace off {

    constexpr const char* CLIENT_DLL = "client.dll";
    constexpr const char* ENGINE_DLL = "engine2.dll";

    constexpr uintptr_t dwEntityList            = 0x270D5B0;
    constexpr uintptr_t dwLocalPlayerPawn       = 0x2557AB8;
    constexpr uintptr_t dwLocalPlayerController = 0x252F300;
    constexpr uintptr_t dwViewMatrix            = 0x255D3D0;
    constexpr uintptr_t dwCSGOInput             = 0x256D560;
    constexpr uintptr_t dwPlantedC4             = 0x24BDBE8;
    constexpr uintptr_t dwWeaponC4              = 0x24B8F80;
    constexpr uintptr_t dwGameRules             = 0x25573F8;

    constexpr uintptr_t rulesProxyGameRules    = 0x600;
    constexpr uintptr_t rulesModeRules         = 0xDA0;

    constexpr uintptr_t cmd_array               = 0xBE0;
    constexpr uintptr_t cmd_record_stride       = 0x60;
    constexpr uintptr_t cmd_angle               = 0x10;

    constexpr uintptr_t dwViewAngles            = 0x256DBE8;

    constexpr int       viewMatrix_vscale       = 6;

    constexpr uintptr_t cmdAngleHookSite = 0xCF2F32;
    constexpr uintptr_t cmdAngleSource   = 0x10;
    constexpr uintptr_t cmdAnglePitch    = 0x18;
    constexpr uintptr_t cmdAngleYaw      = 0x1C;
    constexpr uintptr_t cmdAngleRoll     = 0x20;

    constexpr uintptr_t entity_chunk_base  = 0x10;
    constexpr int       entity_chunk_count = 16;
    constexpr int       entity_chunk_shift = 9;
    constexpr int       entity_slot_mask   = 0x1FF;
    constexpr uintptr_t entity_slot_stride = 0x70;
    constexpr uintptr_t entity_slot_ident  = 0x0;
    constexpr uintptr_t identity_entity    = 0x0;
    constexpr uintptr_t identity_designer  = 0x20;
    constexpr uintptr_t instance_identity  = 0x10;

    constexpr uintptr_t m_iHealth           = 0x34C;
    constexpr uintptr_t m_iTeamNum          = 0x3E7;
    constexpr uintptr_t m_lifeState         = 0x354;
    constexpr uintptr_t m_pGameSceneNode    = 0x330;
    constexpr uintptr_t m_vecViewOffset     = 0xF60;
    constexpr uintptr_t m_hOwnerEntity      = 0x520;
    constexpr uintptr_t m_flSimulationTime  = 0x3B8;
    constexpr uintptr_t m_Glow              = 0xDE8;
    constexpr uintptr_t m_clrRender         = 0xCA0;
    constexpr uintptr_t m_entitySpottedState = 0x1EB8;
    constexpr uintptr_t m_bSpotted          = 0x8;

    constexpr uintptr_t glow_type        = 0x30;
    constexpr uintptr_t glow_team        = 0x34;
    constexpr uintptr_t glow_range       = 0x38;
    constexpr uintptr_t glow_range_min   = 0x3C;
    constexpr uintptr_t glow_color       = 0x40;
    constexpr uintptr_t glow_time        = 0x48;
    constexpr uintptr_t glow_start_time  = 0x4C;
    constexpr uintptr_t glow_active      = 0x51;

    constexpr uintptr_t m_pWeaponServices = 0x12F0;
    constexpr uintptr_t m_pCameraServices = 0x1328;
    constexpr uintptr_t m_hActiveWeapon   = 0x60;
    constexpr uintptr_t m_hMyWeapons      = 0x48;
    constexpr uintptr_t m_vecViewPunch    = 0x48;
    constexpr uintptr_t m_pAimPunchServices = 0x1598;
    constexpr uintptr_t m_iShotsFired     = 0x1EE8;

    constexpr uintptr_t aimpunch_predictable   = 0x50;
    constexpr uintptr_t aimpunch_pred_vel      = 0x5C;
    constexpr uintptr_t aimpunch_unpredictable = 0xA4;

    constexpr uintptr_t aimpunch_pred_samples   = 0x88;
    constexpr uintptr_t aimpunch_unpred_samples = 0xD0;

    constexpr uintptr_t m_iClip1            = 0x1928;
    constexpr uintptr_t m_bInReload         = 0x1A7C;
    constexpr uintptr_t m_fAccuracyPenalty  = 0x1A58;
    constexpr uintptr_t m_iRecoilIndex      = 0x1A64;
    constexpr uintptr_t m_flRecoilIndex     = 0x1A68;

    constexpr uintptr_t c4_ticking          = 0x1288;
    constexpr uintptr_t c4_site             = 0x128C;
    constexpr uintptr_t c4_blow             = 0x12B8;
    constexpr uintptr_t c4_cannot_defuse    = 0x12BC;
    constexpr uintptr_t c4_timer_length     = 0x12C0;
    constexpr uintptr_t c4_being_defused    = 0x12C4;
    constexpr uintptr_t c4_activated        = 0x12D0;
    constexpr uintptr_t c4_defuse_length    = 0x12D4;
    constexpr uintptr_t c4_defuse_countdown = 0x12D8;
    constexpr uintptr_t c4_defused          = 0x12DC;

    constexpr uintptr_t m_vecAbsOrigin   = 0xC8;
    constexpr uintptr_t m_bDormant       = 0x103;
    constexpr uintptr_t m_modelState     = 0x140;
    constexpr uintptr_t boneArray_ptr    = 0x80;
    constexpr uintptr_t BONE_STRIDE      = 0x20;

    constexpr int BONE_PELVIS  = 1;
    constexpr int BONE_SPINE1  = 2;
    constexpr int BONE_SPINE2  = 3;
    constexpr int BONE_SPINE3  = 4;
    constexpr int BONE_NECK    = 5;
    constexpr int BONE_HEAD    = 6;
    constexpr int BONE_L_CLAV  = 8;
    constexpr int BONE_L_UPARM = 9;
    constexpr int BONE_L_LOARM = 10;
    constexpr int BONE_L_HAND  = 11;
    constexpr int BONE_R_CLAV  = 12;
    constexpr int BONE_R_UPARM = 13;
    constexpr int BONE_R_LOARM = 14;
    constexpr int BONE_R_HAND  = 15;
    constexpr int BONE_L_HIP   = 17;
    constexpr int BONE_L_KNEE  = 18;
    constexpr int BONE_L_FOOT  = 19;
    constexpr int BONE_R_HIP   = 20;
    constexpr int BONE_R_KNEE  = 21;
    constexpr int BONE_R_FOOT  = 22;
    constexpr int BONE_MAX     = 23;

    struct BoneLink { int a, b; };
    constexpr BoneLink skeleton_links[] = {
        { BONE_PELVIS, BONE_SPINE1 }, { BONE_SPINE1, BONE_SPINE2 },
        { BONE_SPINE2, BONE_SPINE3 }, { BONE_SPINE3, BONE_NECK },
        { BONE_NECK,   BONE_HEAD   },
        { BONE_SPINE3, BONE_L_CLAV }, { BONE_L_CLAV, BONE_L_UPARM },
        { BONE_L_UPARM, BONE_L_LOARM }, { BONE_L_LOARM, BONE_L_HAND },
        { BONE_SPINE3, BONE_R_CLAV }, { BONE_R_CLAV, BONE_R_UPARM },
        { BONE_R_UPARM, BONE_R_LOARM }, { BONE_R_LOARM, BONE_R_HAND },
        { BONE_PELVIS, BONE_L_HIP }, { BONE_L_HIP, BONE_L_KNEE },
        { BONE_L_KNEE, BONE_L_FOOT },
        { BONE_PELVIS, BONE_R_HIP }, { BONE_R_HIP, BONE_R_KNEE },
        { BONE_R_KNEE, BONE_R_FOOT },
    };
    constexpr int skeleton_link_count =
        static_cast<int>(sizeof(skeleton_links) / sizeof(skeleton_links[0]));

    constexpr uintptr_t m_hPlayerPawn          = 0x92C;
    constexpr uintptr_t m_sSanitizedPlayerName = 0x878;

    constexpr uintptr_t dwNetworkGameClient = 0x9AFB90;
    constexpr uintptr_t net_signOnState     = 0x230;
    constexpr uintptr_t net_clientTick      = 0x398;

    constexpr int max_entities = 128;
    constexpr int max_esp_players = 32;
    constexpr int max_esp_items = 64;

}

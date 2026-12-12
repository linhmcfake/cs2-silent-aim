#pragma once

#include <windows.h>

struct AimCfg {
    bool  enabled   = true;
    int   key       = 0x01;
    bool  hold      = true;
    float fov       = 12.0f;
    float smooth    = 0.0f;
    int   bone      = 6;
    bool  teamCheck = true;
    bool  noRecoil  = false;
    bool  rcs       = true;
    bool  autoFire  = false;
    float fireDelay = 0.06f;
};

struct Config {
    AimCfg aim;
};

Config& Cfg();

void InitConfig(HMODULE self);
void InitConfigFromPath(const wchar_t* path);
void ConfigSetPath(const wchar_t* path);
void ConfigSetStageSink(volatile LONG* sink);
bool ConfigLoad();
const wchar_t* ConfigPath();

# cs2-silent-aim

CS2 silent aim: an external command-angle writer for Counter-Strike 2. A 64-bit
DLL is mapped into `cs2.exe` by a manual PE mapper, detours the client's
command-build site, and rewrites the outgoing `CUserCmd` view angles when the aim
key is held. The camera field is never written, so the crosshair stays where the
player points it.

No overlay, no ImGui, no menu process. The module is one aim producer thread, one
entity walk, one detour.

## Layout

```
include/offsets.h   client.dll RVAs, entity layout, bone indices
include/sdk.h       Vector / QAngle maths
include/mem.h       guarded in-process read/write, PEB module lookup
include/config.h    AimCfg / Config
src/main.cpp        entity walk, target pick, plan publish, detour handler
src/config.cpp      flat-key JSON reader
injector/mapper.cpp manual PE mapper + detour installer
build.ps1           one cl.exe invocation
build-all.ps1       builds both artifacts into build/
cs2menu.json        default configuration, read next to the DLL
```

## Build

Requires MSVC build tools and the Windows 10/11 SDK. The scripts locate both;
nothing is hard-coded to an install path.

```
powershell -NoProfile -ExecutionPolicy Bypass -File .\build-all.ps1
```

Output:

```
build/silentaim.dll
build/mapper.exe
build/cs2menu.json
```

## Run

```
.\build\mapper.exe cs2 .\build\silentaim.dll
```

`mapper.exe` accepts a pid or an image name, maps the DLL without registering it in
the loader list, applies the base relocations and imports, and starts the exported
`Start` on a remote thread. The detour is written at `client.dll+0xCF2F32`.

The game must be at the main menu before mapping; the module resolves `client.dll`
and `engine2.dll` from the PEB on its own.

## Config

`cs2menu.json` sits next to the DLL and is read once on the worker thread.

| key | type | meaning |
| --- | --- | --- |
| `aim.enabled` | bool | master switch |
| `aim.key` | int | virtual-key code, `1` = left mouse |
| `aim.hold` | bool | hold the key, `false` = toggle |
| `aim.fov` | float | angular cone in degrees from the current view |
| `aim.smooth` | float | `0` = snap, `100` = slowest |
| `aim.bone` | int | bone index, `6` = head |
| `aim.teamCheck` | bool | skip same-team pawns |
| `aim.rcs` | bool | subtract the live aim punch from the written angle |
| `aim.noRecoil` | bool | zero the visual view punch |
| `aim.autoFire` | bool | fire while a target is inside the cone |
| `aim.fireDelay` | float | seconds between auto-fire shots |

`F8` toggles the team check at runtime, for free-for-all modes the convar probe
does not recognise.

## Offsets

Every RVA in `include/offsets.h` is build-specific. They were resolved against
client.dll `2000948`, patch `1.42.0.0`. A game update moves them; re-dump and
refresh the block before use.

## Diagnostics

`g_steer` is exported. It is a flat struct of counters the detour and the worker
write: `handlerCalls` (command records seen), `armed` (angles written), `targets`
(ticks with a pawn in the cone), `entCount`, `gate`, `punchPitch`, `punchYaw`.
Read it from an external process to confirm the detour is on the command path.

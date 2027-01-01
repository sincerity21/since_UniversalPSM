# UniversalPSM (`since_UniversalPSM`) — Runtime Universal PSM Manager for Ace Combat 7

Self-contained Win64 C++ runtime mod (with thin UE4SS v3 Lua shim) for *Ace Combat 7: Skies Unknown* supporting **any Post-Top Gun build** (May 2022 `TimeDateStamp = 0x625D5729` onward, with instant fast-path on the November 2022 Steam build: `TimeDateStamp = 0x6362748E`, `SizeOfImage = 0x0441A000`, PDB GUID `BFEE1AE9FC774087834E9CCE6D7D07CA-1`).

**UniversalPSM v1.3.0** provides a single `.ini` file to configure **Post-Stall Maneuver (PSM)** capability universally across **every** aircraft — base, DLC, VR, and custom add-on jets (past and future) — with **zero `.pak` edits**, **zero `PlayerPlaneConfig_*` DataTable overrides**, and **instant mid-flight reload**.

- **1 hook total** (`0x0081A140`), strict two-phase W^X trampoline, lock-free 64-bit atomic live-reload config snapshots, shutdown hook draining, static CRT (`/MT`), and imports **only `KERNEL32.dll`**.
- **Zero overlap** with `TrueOrdnance`, `UnifiedTargetMnK`, `RuntimeAudioLoader`, `SkipIntro`, `VrHmcs`, or `PlaneDisabler`.
- **Singleplayer-safe by design:** Automatically stands down to stock aircraft capabilities whenever `UWorld::NetDriver` is active (online Multiplayer sessions).

---

## Features

### PSM Capability Modes (`Mode`)

| `Mode` | Aliases | Effect |
| --- | --- | --- |
| **`default`** *(shipped default)* | `stock`, `off`, `0` | Pass-through — keeps every aircraft's normal PSM. *(If `MaxSpeed` is set, still overrides the entry speed limit on planes that already have PSM.)* |
| **`disable`** | `disabled`, `none`, `no_psm`, `nopsm` | Disables PSM on **all** aircraft (`EDriftPostStallManeuverability::None`, speed `0`). Normal High-G turns remain unaffected. |
| **`cobra`** | `1` | Grants **Cobra** (partial PSM) to **all** aircraft. |
| **`kulbit`** | `enable`, `enabled`, `all`, `full`, `2` | Grants **Kulbit** (full PSM) to **all** aircraft. |
| **`cap_cobra`** | `capcobra`, `cap`, `limit_cobra` | Caps **Kulbit → Cobra** while leaving non-PSM and Cobra aircraft unchanged. |

### Entry Speed Threshold (`MaxSpeed`)
In *Ace Combat 7*, triggering a PSM requires slowing down to **at or below** the aircraft's entry speed threshold (stock AC7 is **`500 km/h` / `270 kt`**, above the `~100 km/h` / `54 kt` stall floor). Works identically regardless of whether your in-game HUD shows `km/h` or `kt`:

- **`0`** *(or `default` / `stock`)* — Keeps each plane's normal limit, or uses stock **`500 km/h` (`270 kt`)** when granting `cobra`/`kulbit` to a non-PSM jet.
- **`unlimited`** *(or `any` / `all` / `-1`)* — Trigger PSM at **any speed** (sets finite cap `100,000 km/h` / `~54,000 kt`).
- **`<number>`** *(or `<number>kmh` / `km/h`)* — Custom limit in **km/h** (e.g. `500`, `1200kmh`, `3000`; clamped to `50..100,000 km/h`).
- **`<number>kt`** *(or `kts` / `knot` / `knots`)* — Custom limit in **knots** (e.g. `270kt`, `650 kt`, `1620 knots`; `1 kt = 1.852 km/h`).
- **`<number>mph`** — Custom limit in **mph** (e.g. `310mph`).
- Backward-compatible INI key aliases: **`MaxSpeedKmh`** (bare numbers = km/h) and **`MaxSpeedKnots`** / **`MaxSpeedKt`** (bare numbers = knots). `UniversalPSM.log` prints both `km/h` and `kt`.

---

## Requirements

- *Ace Combat 7: Skies Unknown* (any Post-Top Gun build from May 2022 `TimeDateStamp = 0x625D5729` onward, including the latest November 2022 build `0x6362748E` / `SizeOfImage = 0x0441A000`; verified via 64-bit PE header + hook-prologue / dynamic resolver checks, with zero DRM/Steam checks).
- [Unreal Engine 4 Scripting System (UE4SS)](https://www.nexusmods.com/acecombat7skiesunknown/mods/2474) by **kosnag, glgen & Rythus** (uploaded by **kosnagspb**)

---

## Installation (UE4SS v3)

> **Upgrading from v1.1.x or earlier:** Replace **`UniversalPSM.ini`** along with `UniversalPSM.dll` and `Scripts\main.lua` (`VerboseLogging` was renamed to `VerboseLog` in v1.2.0; older INIs log a reminder warning).

1. Build from source (or extract a release archive) and copy `UniversalPSM\` into your game's UE4SS `Mods` folder:
   ```text
   <SteamLibrary>\steamapps\common\ACE COMBAT 7\ue4ss\Mods\UniversalPSM\
     enabled.txt
     UniversalPSM.dll
     UniversalPSM.ini
     Scripts\
       main.lua
   ```
   *(Keep your existing `dwmapi.dll` untouched.)*
2. Edit `UniversalPSM.ini` to pick your desired `Mode` (`default` ships as a safe pass-through).
3. Launch the game and inspect `ue4ss\Mods\UniversalPSM\UniversalPSM.log` (opened with `_SH_DENYWR` shared read access):
   - Expect `=== UniversalPSM v1.3.0 active ===`.

---

## Configuration (`UniversalPSM.ini`)

```ini
[General]

; --- PSM Capability Mode ---
;   default | disable | cobra | kulbit (enable) | cap_cobra
Mode       = default  ; PSM behavior across all player aircraft

; --- Entry Speed Threshold (works identically in km/h or knots HUD) ---
;   0 (stock / 500 km/h fallback) | unlimited | <km/h> | <kt>kt | <mph>mph
MaxSpeed   = 0        ; Entry speed cap (aliases: MaxSpeedKmh, MaxSpeedKnots)

; --- Diagnostics ---
VerboseLog = 1        ; Write per-aircraft PSM state (in km/h and kt) to UniversalPSM.log
```

### Console Commands (UE4SS Console)

| Command | Description |
| --- | --- |
| `universalpsm_reload` | Reload `UniversalPSM.ini` live mid-flight (takes effect on the next flight tick via an atomic 64-bit config snapshot). |
| `universalpsm_status` | Write active hook count, mode, and last observed aircraft PSM state to `UniversalPSM.log`. |

---

## How It Works

| Target | RVA | Prologue | Role |
| --- | --- | --- | --- |
| `APlayerPlane::GetFlightParam` (`IPlayerPlaneParamProvider` vtable `0x027199C0 + 0x08`) | `0x0081A140` | `16` B (RIP-independent) | Calls the original function first so AC7's `FCrc::MemCrc32` check (`0x0081A187`) runs unchanged against the unmodified `FPlayerPlaneConfig` row (`0x280` bytes). For the local player plane (`subobj - 0xB40`, `IsPlayerControlled` vtable `+0x6A0`) in standalone singleplayer (`UWorld::NetDriver` @ `+0x38 == nullptr`), adjusts only the transient output `FlightParam` fields: `+0x270` (`EDriftPostStallManeuverability`) and `+0x238` (`DriftPostStallManeuverSpeedEnd` in `m/s`, converted by `1/3.6`). |

- AI aircraft use separate `AIPlaneConfig` flags (`bCanManeuverKulbit`, `bCanManeuverPugachevsCobra`) and are untouched.
- Normal High-G turn physics remain completely intact in all modes.

---

## Building from Source

Requires MSVC 14.0 (VS 2015) x64 `cl.exe` and Windows 10 SDK (`10.0.22621.0`). Compiles the Post-Top Gun version-safe DLL (`/DAC7_ENABLE_PORTABLE /O2 /MT /W4 /WX`, zero warnings, static CRT, imports **only `KERNEL32.dll`**), embeds `src\version.rc`, stages `dist\UniversalPSM\`, and runs the offline test suite (`tests\test_core.cpp`):

```bat
build.bat
```

Developers can optionally pass a path to their own locally dumped November 2022 `Ace7Game.exe` memory image (`build.bat <path>`) to run offline PE identity, prologue, unit-scale, and forced portable-parity checks.

### Exports (`src/UniversalPSM.def`)
- `luaopen_UniversalPSM(void*)` / `lua_UniversalPSM_Reload(void*)` / `lua_UniversalPSM_Status(void*)` — ABI-neutral Lua entry points.
- `UniversalPSM_Init()` / `UniversalPSM_Shutdown()` / `UniversalPSM_Reload()` / `UniversalPSM_GetStatus()` — native C exports.

---

## AI Usage & Collaboration

Developed collaboratively by **Fawwaz Shahrom (`sincerity21` / `sincerity2103`)** with **Antigravity (Google DeepMind)** (clean-room static analysis of `FPlayerPlaneConfig`, `APlayerPlane::GetFlightParam`, and AC7's flight-engine drift state machine; native C++ detour implementation; thin UE4SS Lua shim; offline tests; and documentation). **v1.1.1** temporarily removed the executable identity gate with **Grok 4.7 (SpaceXAI)**; **v1.2.0** standardized `UniversalPSM.ini` (`VerboseLog`), verified build compatibility via Nov 2022 PE header + prologue checks (zero DRM/Steam checks), and hardened atomic live-reload snapshots and shutdown draining. Grok does not have a GitHub user account, so that work is attributed here and via a `Co-Authored-By:` trailer in git history.

## Credits & Acknowledgments
- **sincerity21 / sincerity2103 (Fawwaz Shahrom)** — Author / Maintainer.
- **Antigravity (Google DeepMind)** — AI collaborator.
- **Grok 4.7 (SpaceXAI)** — AI collaborator (v1.1.1).
- **kosnag, glgen & Rythus** (uploaded by **kosnagspb**) — [Unreal Engine 4 Scripting System (UE4SS)](https://www.nexusmods.com/acecombat7skiesunknown/mods/2474) for Ace Combat 7.
- **RE-UE4SS Contributors** — Upstream [RE-UE4SS](https://github.com/UE4SS-RE/RE-UE4SS) scripting framework.

## Disclaimer & License

This is an unofficial, fan-made community mod containing **no game assets, executables, memory dumps, or decryption keys**. *Ace Combat 7: Skies Unknown* is a trademark of Bandai Namco Entertainment Inc. / Project Aces.

Licensed under the [MIT + No Capture License (MITNC-1.1)](LICENSE) (`LicenseRef-MITNC-1.1`, [the-shop/mitnc](https://github.com/the-shop/mitnc)).

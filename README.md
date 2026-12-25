# UniversalPSM (`since_UniversalPSM`)

Self-contained Win64 C++ runtime mod (with thin UE4SS v3 Lua shim) for *Ace Combat 7: Skies Unknown* (Steam build `2022-11-02T13:45:50Z`, PDB GUID `BFEE1AE9FC774087834E9CCE6D7D07CA-1`).

**UniversalPSM** gives you a single `.ini` toggle to configure **Post-Stall Maneuver (PSM)** capability universally across **every** aircraft — base, DLC, VR, and custom add-on jets (past and future) — with **zero `.pak` edits**, **zero `PlayerPlaneConfig` DataTable mutation**, and **instant mid-flight reload**.

- **1 hook total** (`0x0081A140`), strict two-phase W^X trampoline, static CRT (`/MT`), imports **only `KERNEL32.dll`**, ABI-neutral `luaopen_UniversalPSM` (zero `UE4SS.dll` / `lua*.lib` coupling).
- **Zero overlap** with `TrueOrdnance` (15 hooks), `UnifiedTargetMnK` (4 hooks), `AutoSpw`, `CustomSPW`, or `PlaneDisabler`.
- **Singleplayer-safe by design:** Automatically stands down to stock aircraft capabilities whenever `UWorld::NetDriver` is active (online Multiplayer sessions).

---

## Modes (`UniversalPSM.ini`)

| `Mode` | Aliases | Effect |
| :--- | :--- | :--- |
| **`default`** *(shipped default)* | `stock`, `off`, `0` | Pass-through — keeps every aircraft's normal PSM. *(If `MaxSpeed` is set, still overrides the entry speed limit on planes that already have PSM.)* |
| **`disable`** | `disabled`, `none`, `no_psm`, `nopsm` | Disables PSM on **all** aircraft (`EDriftPostStallManeuverability::None`, speed `0`). Normal High-G turns remain unaffected. |
| **`cobra`** | `1` | Grants **Cobra** (partial PSM) to **all** aircraft. |
| **`kulbit`** | `enable`, `enabled`, `all`, `full`, `2` | Grants **Kulbit** (full PSM) to **all** aircraft. |
| **`cap_cobra`** | `capcobra`, `cap`, `limit_cobra` | Caps **Kulbit → Cobra** while leaving non-PSM and Cobra aircraft unchanged. |

### `MaxSpeed` (Entry Speed Limit — km/h, knots, or unlimited)
In *Ace Combat 7*, triggering a PSM requires slowing down to **at or below** the aircraft's entry speed threshold (stock AC7 is **`500 km/h` / `270 kt`**, down to the plane's `~100 km/h` / `54 kt` floor). Works regardless of whether your in-game HUD shows `km/h` or `kt`.

- **`0`** *(or `default` / `stock`)* — Keeps each plane's normal limit, or uses stock **`500 km/h` (`270 kt`)** when giving `cobra`/`kulbit` to a non-PSM jet.
- **`unlimited`** *(or `any` / `all` / `-1`)* — Trigger PSM at **any speed** (no need to slow down; sets finite cap `100,000 km/h` / `~54,000 kt`).
- **`<number>`** *(or `<number>kmh` / `km/h`)* — Custom limit in **km/h** (e.g. `500`, `1200kmh`, `3000`; clamped to `50..100,000 km/h`).
- **`<number>kt`** *(or `kts` / `knot` / `knots`)* — Custom limit in **knots** (e.g. `270kt`, `650 kt`, `1620 knots`; `1 kt = 1.852 km/h`).
- **`<number>mph`** — Custom limit in **mph** (e.g. `310mph`).
- Backward-compatible INI key aliases: **`MaxSpeedKmh`** (bare numbers = km/h) and **`MaxSpeedKnots`** / **`MaxSpeedKt`** (bare numbers = knots). `UniversalPSM.log` prints both `km/h` and `kt`.

---

## Installation (UE4SS v3)

Requires the [UE4SS custom build for Ace Combat 7 (Nexus Mods #2474)](https://www.nexusmods.com/acecombat7skiesunknown/mods/2474).

1. Build from source (or extract a release archive) and copy `UniversalPSM\` into:
   ```text
   <SteamLibrary>\steamapps\common\ACE COMBAT 7\ue4ss\Mods\UniversalPSM\
     enabled.txt
     UniversalPSM.dll
     UniversalPSM.ini
     Scripts\
       main.lua
   ```
2. Edit `UniversalPSM.ini` to pick your desired `Mode` (`default` ships as a safe pass-through; `[General] VerboseLog = 1` controls detailed logging — if upgrading from v1.1.x, replace `UniversalPSM.ini`).
3. Optional UE4SS console commands (live mid-mission, takes effect on the very next flight tick):
   - `universalpsm_reload` — reload `UniversalPSM.ini`
   - `universalpsm_status` — write hook, mode, and last observed aircraft PSM state to `UniversalPSM.log`

---

## How It Works

| Target | RVA | Prologue | Notes |
| :--- | :--- | :--- | :--- |
| `APlayerPlane::GetFlightParam` (`IPlayerPlaneParamProvider` vtable `0x027199C0 + 0x08`) | `0x0081A140` | `16` B (RIP-independent) | Calls the original function first so AC7's `FCrc::MemCrc32` check (`0x0081A187`) executes unchanged against the unmodified `FPlayerPlaneConfig` row (`0x280` bytes). For the local player plane (`subobj - 0xB40`, `IsPlayerControlled` vtable `+0x6A0`) in standalone singleplayer (`UWorld::NetDriver` @ `+0x38 == nullptr`), adjusts only the transient output `FlightParam` fields: `+0x270` (`EDriftPostStallManeuverability`) and `+0x238` (`DriftPostStallManeuverSpeedEnd` in `m/s`, converted by `1/3.6`). |

- AI aircraft use separate `AIPlaneConfig` flags (`bCanManeuverKulbit`, `bCanManeuverPugachevsCobra`) and are untouched.
- Normal High-G turn physics remain completely intact in all modes.

---

## Building from Source

Requires MSVC x64 `cl.exe` (VS 2015 / `v140` default path in `build.bat`) and Windows 10 SDK (`rc.exe` + headers/libs; tested with `10.0.22621.0`). Compiles with `/O2 /MT /W4 /WX` (static CRT, imports **only `KERNEL32.dll`**), embeds `src\version.rc` (`VS_VERSION_INFO`), stages `dist\UniversalPSM\`, and runs `tests\test_core.cpp`.

```bat
build.bat
```

Pass a local unpacked reference image path (or set `AC7_IMAGE_BIN`) to also verify PE GUID, timestamp, `SizeOfImage`, exact 16-byte hook prologue, and the `1/3.6` unit conversion constant at `0x02703924`:

```bat
build.bat path\to\reference_image.bin
```

---

## AI Usage & Collaboration

Developed collaboratively by **Fawwaz Shahrom (sincerity21 / sincerity2103)** with assistance from **Antigravity (Google DeepMind)** (clean-room static analysis of `FPlayerPlaneConfig`, `APlayerPlane::GetFlightParam`, and AC7's flight-engine drift state machine; native C++ detour implementation; thin UE4SS Lua shim; offline tests; and documentation). **v1.1.1** removed the Steam executable identity gate with **Grok 4.7 (SpaceXAI)**; **v1.2.0** standardized `UniversalPSM.ini` (`VerboseLog`), verified build compatibility via Nov 2022 PE header + prologue checks (zero DRM/Steam checks), and hardened atomic live-reload snapshots and shutdown draining. Grok does not have a GitHub user account, so that work is attributed here and via a `Co-Authored-By:` trailer.

## Credits
- **Grok 4.7 (SpaceXAI)** — AI collaborator (v1.1.1: drop the executable identity gate and ship the release).
- **RE-UE4SS** — Unreal Engine 4/5 Scripting System
- **kosnag / glgen / Rythus** — UE4SS build for Ace Combat 7 (Nexus Mods #2474)

## License

Released under the [MIT License](LICENSE).

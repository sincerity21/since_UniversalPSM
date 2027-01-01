// UniversalPSM v1.3.0 by sincerity2103 — Native Win64 C++ mod for Ace Combat 7: Skies Unknown.
//
// Configurable, universal runtime Post-Stall Maneuver (PSM) override covering all base, DLC,
// VR, and add-on aircraft without editing .pak / PlayerPlaneConfig DataTables.
//
// Hook (1 total, zero overlap with TrueOrdnance / UnifiedTargetMnK / AutoSpw / CustomSPW):
//   1. APlayerPlane::GetFlightParam (0x0081A140, 16 B RIP-independent, secondary vtable +0x08)
//        Calls the original function first so AC7's own FCrc::MemCrc32 check (0x0081A187) runs
//        unchanged against the unmodified FPlayerPlaneConfig row, then adjusts only the output
//        FlightParam fields (+0x270 DriftPostStallManeuverability, +0x238 SpeedEnd in m/s) for
//        the local player plane during standalone singleplayer sessions.
//        Automatically stands down to stock in online multiplayer (UWorld::NetDriver != nullptr).
//
// Static CRT (/MT), imports ONLY KERNEL32.dll, ABI-neutral luaopen_UniversalPSM.

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <share.h>
#include <atomic>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <sstream>
#include <string>

#include "ac7_offsets.h"
#include "config.h"
#ifdef AC7_ENABLE_PORTABLE
#include "psm_resolver.h"
#include "portable/trampoline_v2.h"
#else
#include "trampoline.h"
#endif

namespace {

constexpr const char* kVersion = "1.3.0";
constexpr const char* kAuthor  = "sincerity2103";

using FnGetFlightParam     = ac7::u8(__fastcall*)(void* paramSubobj, void* outFlightParam);
using FnIsPlayerControlled = ac7::u8(__fastcall*)(void* playerPlane);
using FnViewportGetWorld   = void*(__fastcall*)(void* viewport);

struct State {
    CRITICAL_SECTION cs;
    bool             csReady     = false;
    HMODULE          selfModule  = nullptr;
    ac7::u8*         gameBase    = nullptr;
    std::wstring     modDir;
    std::wstring     iniPath;
    std::wstring     logPath;
    FILE*            logFile     = nullptr;

    bool             initialized = false;
    bool             active      = false;
    int              hooksCount  = 0;

    upsm::Config          cfg;
    ac7::u32              configGen = 0u;
    // Single 64-bit atomic snapshot for tear-free per-tick reads inside Hook_GetFlightParam.
    std::atomic<ac7::u64> atomicSnapshot{ 0ull };

#ifdef AC7_ENABLE_PORTABLE
    ac7p::NearTrampolinePool pool;
    ac7p::PortableDetour     detGetFlightParam;
    ac7::u32                 resolvedGetFlightParamRva = ac7::rva::APlayerPlane_GetFlightParam;
    ac7::u32                 resolvedGEngineRva        = ac7::rva::g_Engine;
    std::size_t              resolvedSpeedEndOff       = ac7::kFlightParam_PsmSpeedEndMs;
    std::size_t              resolvedAbilityOff        = ac7::kFlightParam_PsmAbility;
    bool                     usingPortableFallback     = false;
#else
    hook::TrampolinePool pool;
    hook::Detour         detGetFlightParam;
#endif
    std::atomic<ac7::i32> inFlight{ 0 };

    // One-shot transition tracker (written under cs, gated by atomic hasObserved).
    const void*       lastPlane       = nullptr;
    ac7::i32          lastPlaneId     = -1;
    ac7::u32          lastGen         = 0;
    ac7::u32          lastOrigAbility = 0xFFFFFFFFu;
    ac7::u32          lastNewAbility  = 0xFFFFFFFFu;
    ac7::i32          lastOrigKmh     = -1;
    ac7::i32          lastNewKmh      = -1;
    bool              lastUnlimited   = false;
    bool              lastMpStandby   = false;
    std::atomic<bool> hasObserved{ false };
};

State g_State;

struct CsLock {
    explicit CsLock(CRITICAL_SECTION& c) : cs(c) { ::EnterCriticalSection(&cs); }
    ~CsLock() { ::LeaveCriticalSection(&cs); }
    CsLock(const CsLock&) = delete;
    CsLock& operator=(const CsLock&) = delete;
    CRITICAL_SECTION& cs;
};

struct InFlightGuard {
    explicit InFlightGuard(std::atomic<ac7::i32>& c) : counter(c) {
        counter.fetch_add(1, std::memory_order_acquire);
    }
    ~InFlightGuard() {
        counter.fetch_sub(1, std::memory_order_release);
    }
    InFlightGuard(const InFlightGuard&) = delete;
    InFlightGuard& operator=(const InFlightGuard&) = delete;
    std::atomic<ac7::i32>& counter;
};

void PublishAtomicConfigLocked() {
    g_State.configGen = (g_State.configGen + 1u) & upsm::kConfigGenMask;
    if (g_State.configGen == 0u) {
        g_State.configGen = 1u;
    }
    const ac7::u64 packed = upsm::PackConfigSnapshot(g_State.cfg, g_State.configGen);
    g_State.atomicSnapshot.store(packed, std::memory_order_release);
}

bool ReadLoadedPe64Info(const ac7::u8* base, ac7::u32* outStamp, ac7::u32* outSizeOfImage) {
#ifdef AC7_ENABLE_PORTABLE
    if (!base || !ac7p::IsCommittedReadable(base, 0x40u)) {
        return false;
    }
#else
    if (!base || !hook::IsCommittedReadable(base, 0x40u)) {
        return false;
    }
#endif
    ac7::u32 e_lfanew = 0;
    for (int i = 0; i < 4; ++i) {
        e_lfanew |= static_cast<ac7::u32>(base[0x3C + i]) << (i * 8);
    }
    if (e_lfanew < 0x40u || e_lfanew > 0x1000u) {
        return false;
    }
    const std::size_t headerEnd = static_cast<std::size_t>(e_lfanew) + 0x108u;
#ifdef AC7_ENABLE_PORTABLE
    if (!ac7p::IsCommittedReadable(base + e_lfanew, 0x108u)) {
        return false;
    }
#else
    if (!hook::IsCommittedReadable(base + e_lfanew, 0x108u)) {
        return false;
    }
#endif
    return ac7::ReadPe64ImageInfo(base, headerEnd, outStamp, outSizeOfImage);
}

void InitPaths(HMODULE mod) {
    wchar_t buf[MAX_PATH * 4] = {};
    const DWORD len = ::GetModuleFileNameW(mod, buf, static_cast<DWORD>(_countof(buf)));
    const std::wstring full(buf, len);
    const std::size_t slash = full.find_last_of(L"\\/");
    g_State.modDir  = (slash != std::wstring::npos) ? full.substr(0, slash) : L".";
    g_State.iniPath = g_State.modDir + L"\\UniversalPSM.ini";
    g_State.logPath = g_State.modDir + L"\\UniversalPSM.log";
}

void OpenLog() {
    if (g_State.logFile) {
        std::fclose(g_State.logFile);
        g_State.logFile = nullptr;
    }
    // Shared read access (_SH_DENYWR) so UniversalPSM.log can be tailed live while AC7 runs.
    g_State.logFile = ::_wfsopen(g_State.logPath.c_str(), L"w", _SH_DENYWR);
}

void CloseLog() {
    if (g_State.logFile) {
        std::fflush(g_State.logFile);
        std::fclose(g_State.logFile);
        g_State.logFile = nullptr;
    }
}

void LogInfo(const char* fmt, ...) {
    if (!g_State.logFile) {
        return;
    }
    SYSTEMTIME st = {};
    ::GetLocalTime(&st);
    char msg[1024] = {};
    std::va_list args;
    va_start(args, fmt);
    std::vsnprintf(msg, sizeof(msg), fmt, args);
    va_end(args);
    std::fprintf(g_State.logFile, "[%02u:%02u:%02u.%03u] %s\n",
        st.wHour, st.wMinute, st.wSecond, st.wMilliseconds, msg);
    std::fflush(g_State.logFile);
}

std::string FormatSpeedDual(ac7::i32 kmh, bool isUnlimited) {
    if (isUnlimited) {
        return "unlimited";
    }
    const ac7::i32 kt = upsm::KmhToRoundedKnots(static_cast<float>(kmh));
    char buf[64] = {};
    std::snprintf(buf, sizeof(buf), "%d km/h / %d kt", kmh, kt);
    return buf;
}

bool LoadConfigFromDiskLocked(bool* outInvalidMode, bool* outInvalidSpeed) {
    if (outInvalidMode) {
        *outInvalidMode = false;
    }
    if (outInvalidSpeed) {
        *outInvalidSpeed = false;
    }
    std::ifstream ifs(g_State.iniPath.c_str(), std::ios::in | std::ios::binary);
    if (!ifs.is_open()) {
        g_State.cfg = upsm::Config();
        PublishAtomicConfigLocked();
        LogInfo("UniversalPSM.ini not found; using built-in defaults (Mode=default, MaxSpeed=0).");
        return false;
    }
    std::ostringstream oss;
    oss << ifs.rdbuf();
    g_State.cfg = upsm::ParseIniText(oss.str(), outInvalidMode, outInvalidSpeed);
    PublishAtomicConfigLocked();
    if (g_State.cfg.hasOutdatedIni) {
        LogInfo("WARN: Outdated UniversalPSM.ini detected (%s) — please replace UniversalPSM.ini with v%s.",
            g_State.cfg.outdatedDetail.c_str(), kVersion);
    }
    return true;
}

void LogConfigSummaryLocked(const char* prefix) {
    if (g_State.cfg.unlimitedSpeed) {
        LogInfo("%s: Mode=%s MaxSpeed=unlimited (any speed) VerboseLog=%d (online MP auto-standby=on)",
            prefix,
            upsm::ModeToString(g_State.cfg.mode),
            g_State.cfg.verboseLogging ? 1 : 0);
    } else if (g_State.cfg.maxSpeedKmh > 0.0f) {
        const ac7::i32 kmh = static_cast<ac7::i32>(std::floor(g_State.cfg.maxSpeedKmh + 0.5f));
        const ac7::i32 kt  = upsm::KmhToRoundedKnots(g_State.cfg.maxSpeedKmh);
        LogInfo("%s: Mode=%s MaxSpeed=%d km/h (%d kt) VerboseLog=%d (online MP auto-standby=on)",
            prefix,
            upsm::ModeToString(g_State.cfg.mode),
            kmh, kt,
            g_State.cfg.verboseLogging ? 1 : 0);
    } else {
        LogInfo("%s: Mode=%s MaxSpeed=default (stock / 500 km/h = 270 kt fallback) VerboseLog=%d (online MP auto-standby=on)",
            prefix,
            upsm::ModeToString(g_State.cfg.mode),
            g_State.cfg.verboseLogging ? 1 : 0);
    }
}

// Returns true when UWorld has an active UNetDriver* (online multiplayer client or listen server).
bool IsOnlineMultiplayerWorld(const ac7::u8* gameBase) {
    if (!gameBase) {
        return false;
    }
#ifdef AC7_ENABLE_PORTABLE
    const auto* engine = *reinterpret_cast<const ac7::u8* const*>(gameBase + g_State.resolvedGEngineRva);
#else
    const auto* engine = *reinterpret_cast<const ac7::u8* const*>(gameBase + ac7::rva::g_Engine);
#endif
    if (!engine) {
        return false;
    }
    auto* viewport = *reinterpret_cast<void* const*>(engine + ac7::kEngine_GameViewport);
    if (!viewport) {
        return false;
    }
    void** vtbl = *reinterpret_cast<void***>(viewport);
    if (!vtbl) {
        return false;
    }
    const auto fnGetWorld = reinterpret_cast<FnViewportGetWorld>(vtbl[ac7::kViewport_VtblGetWorld / sizeof(void*)]);
    if (!fnGetWorld) {
        return false;
    }
    const auto* world = static_cast<const ac7::u8*>(fnGetWorld(viewport));
    if (!world) {
        return false;
    }
    const void* netDriver = *reinterpret_cast<void* const*>(world + ac7::kWorld_NetDriver);
    return netDriver != nullptr;
}

inline ac7::i32 MsToRoundedKmh(float ms) {
    if (!std::isfinite(ms) || ms <= 0.0f) {
        return 0;
    }
    return static_cast<ac7::i32>(std::floor(ms * 3.6f + 0.5f));
}

// Hook #1: APlayerPlane::IPlayerPlaneParamProvider::GetFlightParam (0x0081A140)
ac7::u8 __fastcall Hook_GetFlightParam(void* paramSubobj, void* outFlightParam) {
    InFlightGuard guard(g_State.inFlight);
    const auto orig = g_State.detGetFlightParam.Original<FnGetFlightParam>();
    const ac7::u8 ok = orig(paramSubobj, outFlightParam);
    if (ok == 0 || !paramSubobj || !outFlightParam) {
        return ok;
    }

    auto* plane = static_cast<ac7::u8*>(paramSubobj) - ac7::kPlane_ParamSubobjOffset;
    const auto* objHdr = reinterpret_cast<const ac7::UObjectHeader*>(plane);
    if (!ac7::IsValidUObject(objHdr)) {
        return ok;
    }
    const auto fnIsPlayer = reinterpret_cast<FnIsPlayerControlled>(
        objHdr->VTable[ac7::kPlane_VtblIsPlayerCtrl / sizeof(void*)]);
    if (!fnIsPlayer || fnIsPlayer(plane) == 0) {
        return ok;
    }

    auto* out = static_cast<ac7::u8*>(outFlightParam);
#ifdef AC7_ENABLE_PORTABLE
    auto* pAbility = reinterpret_cast<ac7::u32*>(out + g_State.resolvedAbilityOff);
    auto* pSpeedMs = reinterpret_cast<ac7::f32*>(out + g_State.resolvedSpeedEndOff);
#else
    auto* pAbility = reinterpret_cast<ac7::u32*>(out + ac7::kFlightParam_PsmAbility);
    auto* pSpeedMs = reinterpret_cast<ac7::f32*>(out + ac7::kFlightParam_PsmSpeedEndMs);
#endif

    const ac7::u32 origAbility = *pAbility;
    const float    origSpeedMs = *pSpeedMs;

    upsm::Config snap;
    ac7::u32 gen = 0u;
    upsm::UnpackConfigSnapshot(g_State.atomicSnapshot.load(std::memory_order_acquire), snap, gen);

    const bool mpStandby = IsOnlineMultiplayerWorld(g_State.gameBase);
    upsm::PsmOutput res{ origAbility, origSpeedMs, false, false };
    if (!mpStandby) {
        res = upsm::ComputePsmOutput(snap, origAbility, origSpeedMs);
        if (res.changed) {
            *pAbility = res.ability;
            *pSpeedMs = res.speedEndMs;
        }
    }

    const ac7::i32 origKmh = MsToRoundedKmh(origSpeedMs);
    const ac7::i32 newKmh  = MsToRoundedKmh(res.speedEndMs);

    // Fast path: skip lock & logging once this plane/config state has already been recorded.
    if (g_State.hasObserved.load(std::memory_order_acquire)
        && g_State.lastPlane == plane
        && g_State.lastGen == gen
        && g_State.lastOrigAbility == origAbility
        && g_State.lastNewAbility == res.ability
        && g_State.lastOrigKmh == origKmh
        && g_State.lastNewKmh == newKmh
        && g_State.lastUnlimited == res.isUnlimited
        && g_State.lastMpStandby == mpStandby)
    {
        return ok;
    }

    const ac7::i32 planeId = *reinterpret_cast<const ac7::i32*>(plane + ac7::kPlane_PlaneTypeID);
    const std::string origStr = FormatSpeedDual(origKmh, false);
    const std::string newStr  = FormatSpeedDual(newKmh, res.isUnlimited);
    CsLock lock(g_State.cs);
    g_State.lastPlane       = plane;
    g_State.lastPlaneId     = planeId;
    g_State.lastGen         = gen;
    g_State.lastOrigAbility = origAbility;
    g_State.lastNewAbility  = res.ability;
    g_State.lastOrigKmh     = origKmh;
    g_State.lastNewKmh      = newKmh;
    g_State.lastUnlimited   = res.isUnlimited;
    g_State.lastMpStandby   = mpStandby;
    g_State.hasObserved.store(true, std::memory_order_release);

    if (mpStandby) {
        LogInfo("Online multiplayer detected (NetDriver active); standing down to stock PSM on planeID=%d (%s, %s).",
            planeId, upsm::AbilityToString(origAbility), origStr.c_str());
    } else if (res.changed) {
        LogInfo("PSM override on planeID=%d (mode=%s): stock=%s (%s) -> active=%s (%s).",
            planeId,
            upsm::ModeToString(snap.mode),
            upsm::AbilityToString(origAbility), origStr.c_str(),
            upsm::AbilityToString(res.ability), newStr.c_str());
    } else if (snap.verboseLogging) {
        LogInfo("PSM pass-through on planeID=%d (mode=%s): %s (%s).",
            planeId,
            upsm::ModeToString(snap.mode),
            upsm::AbilityToString(origAbility), origStr.c_str());
    }
    return ok;
}

} // namespace

extern "C" {

int __stdcall UniversalPSM_Init() {
    CsLock lock(g_State.cs);
    if (g_State.initialized) {
        return g_State.active ? 1 : 0;
    }
    g_State.initialized = true;

    InitPaths(g_State.selfModule);
    OpenLog();
#ifdef AC7_ENABLE_PORTABLE
    LogInfo("=== UniversalPSM v%s (Portable) by %s initializing ===", kVersion, kAuthor);
#else
    LogInfo("=== UniversalPSM v%s by %s initializing ===", kVersion, kAuthor);
#endif

    bool invalidMode = false;
    bool invalidSpeed = false;
    if (LoadConfigFromDiskLocked(&invalidMode, &invalidSpeed)) {
        LogInfo("Loaded UniversalPSM.ini.");
    }
    if (invalidMode) {
        LogInfo("WARN: Unrecognized Mode in UniversalPSM.ini; kept Mode=%s (valid: default, disable, cobra, kulbit, cap_cobra).",
            upsm::ModeToString(g_State.cfg.mode));
    }
    if (invalidSpeed) {
        LogInfo("WARN: Unrecognized MaxSpeed in UniversalPSM.ini (valid: 0/default, unlimited/any, or e.g. 500, 500kmh, 270kt, 310mph).");
    }
    LogConfigSummaryLocked("Config");

    HMODULE exeMod = ::GetModuleHandleW(nullptr);
    if (!exeMod) {
        LogInfo("ERROR: GetModuleHandleW(nullptr) returned null.");
        return 0;
    }
    auto* base = reinterpret_cast<ac7::u8*>(exeMod);
    ac7::u32 stamp = 0;
    ac7::u32 imgSize = 0;
    if (!ReadLoadedPe64Info(base, &stamp, &imgSize)) {
        LogInfo("ERROR: Host executable is not a readable 64-bit PE; 0 hooks installed.");
        return 0;
    }
    LogInfo("Host executable @ %p (TimeDateStamp=0x%08X SizeOfImage=0x%08X).", base, stamp, imgSize);
#ifdef AC7_ENABLE_PORTABLE
    const bool isFastPath = ac7::IsExpectedBuildPeInfo(stamp, imgSize);
    if (isFastPath) {
        g_State.usingPortableFallback     = false;
        g_State.resolvedGetFlightParamRva = ac7::rva::APlayerPlane_GetFlightParam;
        g_State.resolvedGEngineRva        = ac7::rva::g_Engine;
        g_State.resolvedSpeedEndOff       = ac7::kFlightParam_PsmSpeedEndMs;
        g_State.resolvedAbilityOff        = ac7::kFlightParam_PsmAbility;
        LogInfo("Matched Nov 2022 Ace7Game.exe fast-path.");
    } else {
        ac7p::PeImageInfo pe;
        if (!ac7p::ParsePeImage(base, 0, pe)) {
            LogInfo("ERROR: Host executable PE layout could not be parsed; 0 hooks installed.");
            return 0;
        }
        const upsm::ResolvedTargets res = upsm::ResolvePortableTargets(pe);
        if (!res.valid) {
            LogInfo("ERROR: Portable resolver refused host executable (%s); 0 hooks installed.",
                res.failReason ? res.failReason : "unknown");
            return 0;
        }
        g_State.usingPortableFallback     = true;
        g_State.resolvedGetFlightParamRva = res.getFlightParamRva;
        g_State.resolvedGEngineRva        = res.gEngineRva;
        g_State.resolvedSpeedEndOff       = res.flightParamSpeedEndOff;
        g_State.resolvedAbilityOff        = res.flightParamAbilityOff;
        LogInfo("Portable resolver matched Ace7Game.exe: GetFlightParam=0x%08X GEngine=0x%08X SpeedEnd=+0x%X Ability=+0x%X.",
            g_State.resolvedGetFlightParamRva,
            g_State.resolvedGEngineRva,
            static_cast<unsigned>(g_State.resolvedSpeedEndOff),
            static_cast<unsigned>(g_State.resolvedAbilityOff));
    }
    g_State.gameBase = base;

    if (!g_State.pool.InitNear(base, 2)) {
        LogInfo("ERROR: VirtualAlloc failed for near trampoline pool.");
        return 0;
    }

    // Strict two-phase W^X: Prepare (RW) -> LockReadExec (RX) -> Commit target patch.
    const bool prepared = isFastPath
        ? g_State.detGetFlightParam.PrepareVerified(
            g_State.pool,
            base + g_State.resolvedGetFlightParamRva,
            reinterpret_cast<void*>(&Hook_GetFlightParam),
            ac7::kPrologue_GetFlightParam,
            sizeof(ac7::kPrologue_GetFlightParam))
        : g_State.detGetFlightParam.PrepareDynamic(
            g_State.pool,
            base + g_State.resolvedGetFlightParamRva,
            reinterpret_cast<void*>(&Hook_GetFlightParam));
    if (!prepared) {
        LogInfo("ERROR: Detour prepare failed at APlayerPlane_GetFlightParam (0x%08X); aborting.",
            g_State.resolvedGetFlightParamRva);
        g_State.pool.Destroy();
        return 0;
    }
#else
    if (!ac7::IsExpectedBuildPeInfo(stamp, imgSize)) {
        LogInfo("ERROR: Host executable does not match supported Nov 2022 Ace7Game.exe build (expected TimeDateStamp=0x%08X SizeOfImage=0x%08X); 0 hooks installed.",
            ac7::kExpectedTimeDateStamp, ac7::kExpectedSizeOfImage);
        return 0;
    }
    g_State.gameBase = base;

    if (!g_State.pool.Init(2)) {
        LogInfo("ERROR: VirtualAlloc failed for trampoline pool.");
        return 0;
    }

    // Strict two-phase W^X: Prepare (RW) -> LockReadExec (RX) -> Commit target patch.
    if (!g_State.detGetFlightParam.Prepare(
            g_State.pool,
            base + ac7::rva::APlayerPlane_GetFlightParam,
            reinterpret_cast<void*>(&Hook_GetFlightParam),
            ac7::kPrologue_GetFlightParam,
            sizeof(ac7::kPrologue_GetFlightParam)))
    {
        LogInfo("ERROR: Prologue mismatch at APlayerPlane_GetFlightParam (0x%08X); aborting.",
            ac7::rva::APlayerPlane_GetFlightParam);
        g_State.pool.Destroy();
        return 0;
    }
#endif

    if (!g_State.pool.LockReadExec()) {
        LogInfo("ERROR: VirtualProtect(PAGE_EXECUTE_READ) failed on trampoline pool; aborting.");
        g_State.detGetFlightParam.DiscardPrepared();
        g_State.pool.Destroy();
        return 0;
    }

    if (!g_State.detGetFlightParam.Commit()) {
#ifdef AC7_ENABLE_PORTABLE
        LogInfo("ERROR: Failed patching APlayerPlane_GetFlightParam (0x%08X); aborting.",
            g_State.resolvedGetFlightParamRva);
#else
        LogInfo("ERROR: Failed patching APlayerPlane_GetFlightParam (0x%08X); aborting.",
            ac7::rva::APlayerPlane_GetFlightParam);
#endif
        g_State.detGetFlightParam.DiscardPrepared();
        g_State.pool.Destroy();
        return 0;
    }

    g_State.hooksCount = 1;
    g_State.active = true;
#ifdef AC7_ENABLE_PORTABLE
    LogInfo("Installed 1 hook: APlayerPlane_GetFlightParam (0x%08X, mode=%s, stolen=%zu B).",
        g_State.resolvedGetFlightParamRva,
        g_State.usingPortableFallback ? "portable" : "fast-path",
        g_State.detGetFlightParam.StolenLen());
#else
    LogInfo("Installed 1 hook: APlayerPlane_GetFlightParam (0x%08X).", ac7::rva::APlayerPlane_GetFlightParam);
#endif
    LogInfo("=== UniversalPSM v%s active (mode=%s) ===", kVersion, upsm::ModeToString(g_State.cfg.mode));
    return 1;
}

void __stdcall UniversalPSM_Shutdown() {
    if (!g_State.csReady) {
        return;
    }
    CsLock lock(g_State.cs);
    if (g_State.active) {
        LogInfo("Shutting down UniversalPSM (removing %d hook)...", g_State.hooksCount);
        g_State.detGetFlightParam.Uninstall();
        for (int attempt = 0; attempt < 100 && g_State.inFlight.load(std::memory_order_acquire) > 0; ++attempt) {
            ::Sleep(1);
        }
        if (g_State.inFlight.load(std::memory_order_acquire) == 0) {
            g_State.pool.Destroy();
        } else {
            LogInfo("WARN: Hook invocation still in flight during shutdown; leaving trampoline pool mapped.");
        }
        g_State.hooksCount = 0;
        g_State.active = false;
        g_State.hasObserved.store(false, std::memory_order_release);
        g_State.lastPlane = nullptr;
    }
    g_State.initialized = false;
    CloseLog();
}

int __stdcall UniversalPSM_Reload() {
    if (!g_State.csReady) {
        return 0;
    }
    CsLock lock(g_State.cs);
    if (!g_State.initialized) {
        return 0;
    }
    LogInfo("Reloading UniversalPSM.ini...");
    bool invalidMode = false;
    bool invalidSpeed = false;
    LoadConfigFromDiskLocked(&invalidMode, &invalidSpeed);
    if (invalidMode) {
        LogInfo("WARN: Unrecognized Mode in UniversalPSM.ini; kept Mode=%s (valid: default, disable, cobra, kulbit, cap_cobra).",
            upsm::ModeToString(g_State.cfg.mode));
    }
    if (invalidSpeed) {
        LogInfo("WARN: Unrecognized MaxSpeed in UniversalPSM.ini (valid: 0/default, unlimited/any, or e.g. 500, 500kmh, 270kt, 310mph).");
    }
    LogConfigSummaryLocked("Config");
    return g_State.active ? 1 : 0;
}

int __stdcall UniversalPSM_GetStatus() {
    if (!g_State.csReady) {
        return 0;
    }
    CsLock lock(g_State.cs);
    if (g_State.hasObserved.load(std::memory_order_acquire)) {
        const std::string origStr = FormatSpeedDual(g_State.lastOrigKmh, false);
        const std::string newStr  = FormatSpeedDual(g_State.lastNewKmh, g_State.lastUnlimited);
        LogInfo("Status: active=%d hooks=%d mpStandby=%d lastPlaneID=%d stock=%s (%s) activePsm=%s (%s)",
            g_State.active ? 1 : 0,
            g_State.hooksCount,
            g_State.lastMpStandby ? 1 : 0,
            g_State.lastPlaneId,
            upsm::AbilityToString(g_State.lastOrigAbility), origStr.c_str(),
            upsm::AbilityToString(g_State.lastNewAbility), newStr.c_str());
    } else {
        LogInfo("Status: active=%d hooks=%d (no player flight tick observed yet)",
            g_State.active ? 1 : 0,
            g_State.hooksCount);
    }
    LogConfigSummaryLocked("Config");
    return g_State.active ? g_State.hooksCount : 0;
}

// ABI-neutral Lua 5.x entry points (return 0 stack results without touching lua_State*).
int __cdecl luaopen_UniversalPSM(void* /*luaState*/) {
    UniversalPSM_Init();
    return 0;
}

int __cdecl lua_UniversalPSM_Reload(void* /*luaState*/) {
    UniversalPSM_Reload();
    return 0;
}

int __cdecl lua_UniversalPSM_Status(void* /*luaState*/) {
    UniversalPSM_GetStatus();
    return 0;
}

} // extern "C"

BOOL WINAPI DllMain(HINSTANCE hinstDLL, DWORD fdwReason, LPVOID lpvReserved) {
    if (fdwReason == DLL_PROCESS_ATTACH) {
        ::DisableThreadLibraryCalls(hinstDLL);
        g_State.selfModule = hinstDLL;
        ::InitializeCriticalSection(&g_State.cs);
        g_State.csReady = true;
    } else if (fdwReason == DLL_PROCESS_DETACH) {
        if (lpvReserved == nullptr) {
            UniversalPSM_Shutdown();
            if (g_State.csReady) {
                ::DeleteCriticalSection(&g_State.cs);
                g_State.csReady = false;
            }
        } else {
            CloseLog();
        }
    }
    return TRUE;
}

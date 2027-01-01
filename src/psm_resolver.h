#pragma once

// UniversalPSM portable post-Top Gun resolver (compiled only when AC7_ENABLE_PORTABLE is defined).
// Pure C++14 (MSVC 14.0 /MT /W4 /WX), KERNEL32.dll-only.

#include "portable/aob_scan.h"
#include "portable/pdata_unwind.h"
#include "portable/pe_sections.h"

#include <cstddef>
#include <cstdint>
#include <cstring>

namespace upsm {

struct ResolvedTargets {
    std::uint32_t getFlightParamRva;
    std::uint32_t gEngineRva;
    std::size_t   flightParamSpeedEndOff;
    std::size_t   flightParamAbilityOff;
    bool          valid;
    const char*   failReason;
};

inline ResolvedTargets ResolvePortableTargets(const ac7p::PeImageInfo& pe) {
    ResolvedTargets out;
    std::memset(&out, 0, sizeof(out));
    out.failReason = "unknown";

    if (!ac7p::LooksLikeAce7Image(pe)) {
        out.failReason = "host does not resemble Ace7Game.exe shipping image";
        return out;
    }

    // 1. Locate APlayerPlane::GetFlightParam via its unique dual-byte config copy block
    //    (two consecutive mov rax,[rsi+disp32]; movzx ecx,byte ptr [rax+disp32]; mov [rdi+disp32],ecx),
    //    then snap to its exact function entry via .pdata + UNW_FLAG_CHAININFO.
    const ac7p::ScanResult bodyHit = ac7p::ScanTextUnique(
        pe,
        "48 8B 86 ?? ?? ?? ?? 0F B6 88 ?? ?? ?? ?? 89 8F ?? ?? ?? ?? "
        "48 8B 86 ?? ?? ?? ?? 0F B6 88 ?? ?? ?? ?? 89 8F ?? ?? ?? ??");
    if (!bodyHit.IsUnique()) {
        out.failReason = (bodyHit.matchCount == 0u)
            ? "GetFlightParam body AoB signature not found"
            : "GetFlightParam body AoB signature ambiguous";
        return out;
    }

    std::uint32_t fnRoot = 0u;
    if (!ac7p::ResolveFunctionRootRva(pe, bodyHit.firstRva, fnRoot)) {
        out.failReason = "failed resolving GetFlightParam entry via .pdata";
        return out;
    }
    out.getFlightParamRva = fnRoot;

    // 2. Inside GetFlightParam's .pdata chunks, dynamically extract both FlightParam output offsets:
    //    - DriftPostStallManeuverSpeedEnd (FPlayerPlaneConfig +0x258) * (1/3.6) -> [rdi + speedEndOff]
    //    - DriftPostStallManeuverability  (FPlayerPlaneConfig +0x254)           -> [rdi + abilityOff]
    const ac7p::Pattern spdPat = ac7p::ParsePattern(
        "F3 0F 10 88 58 02 00 00 F3 0F 59 CE F3 0F 11 8F ?? ?? ?? ??");
    const ac7p::Pattern ablPat = ac7p::ParsePattern(
        "0F B6 88 54 02 00 00 89 8F ?? ?? ?? ??");

    std::uint32_t spdMatches = 0u;
    std::uint32_t ablMatches = 0u;
    std::uint32_t spdSite    = 0u;
    std::uint32_t ablSite    = 0u;

    ac7p::ForEachFunctionChunk(pe, fnRoot, [&](std::uint32_t cb, std::uint32_t ce) {
        if (ce <= cb) return;
        const ac7p::ScanResult sr = ac7p::ScanRange(pe, cb, ce - cb, spdPat, 2u);
        if (sr.matchCount > 0u) {
            if (spdMatches == 0u) spdSite = sr.firstRva;
            spdMatches += sr.matchCount;
        }
        const ac7p::ScanResult ar = ac7p::ScanRange(pe, cb, ce - cb, ablPat, 2u);
        if (ar.matchCount > 0u) {
            if (ablMatches == 0u) ablSite = ar.firstRva;
            ablMatches += ar.matchCount;
        }
    });

    if (spdMatches != 1u || ablMatches != 1u) {
        out.failReason = "failed uniquely extracting FlightParam PSM output offsets inside GetFlightParam";
        return out;
    }

    std::uint32_t speedOff = 0u;
    std::uint32_t abilOff  = 0u;
    if (!ac7p::ReadU32At(pe, spdSite + 16u, speedOff) ||
        !ac7p::ReadU32At(pe, ablSite + 9u, abilOff) ||
        speedOff < 0x100u || speedOff > 0x0800u ||
        abilOff < 0x100u || abilOff > 0x0800u ||
        speedOff == abilOff)
    {
        out.failReason = "extracted FlightParam offsets out of plausible range";
        return out;
    }
    out.flightParamSpeedEndOff = static_cast<std::size_t>(speedOff);
    out.flightParamAbilityOff  = static_cast<std::size_t>(abilOff);

    // 3. Resolve GEngine global pointer via unique UE 4.18 Options_ApplyKeyboardKeyAssign load.
    const ac7p::ScanResult engHit = ac7p::ScanTextUnique(
        pe, "48 8B 0D ?? ?? ?? ?? 0F B6 F2 48 8B 89 20 07 00 00 E8 ?? ?? ?? ?? 48 8B F8 48 85 C0");
    if (!engHit.IsUnique() || !ac7p::DecodeRipRel32(pe, engHit.firstRva, 3u, 7u, out.gEngineRva)) {
        out.failReason = "GEngine RIP-relative AoB signature not uniquely found";
        return out;
    }

    out.valid      = true;
    out.failReason = "ok";
    return out;
}

} // namespace upsm

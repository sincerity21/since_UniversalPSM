#pragma once

// UniversalPSM — Verified Steam Ace7Game.exe RVAs, exact instruction bytes,
// and minimal ABI-exact UE 4.18 / Nimbus layout definitions.
// Target build: 2022-11-02T13:45:50Z, PDB GUID BFEE1AE9FC774087834E9CCE6D7D07CA-1.

#include <cstddef>
#include <cstdint>

namespace ac7 {

using u8  = std::uint8_t;
using u16 = std::uint16_t;
using u32 = std::uint32_t;
using u64 = std::uint64_t;
using i32 = std::int32_t;
using f32 = float;

static constexpr u32 kExpectedTimeDateStamp = 0x6362748Eu;
static constexpr u32 kExpectedSizeOfImage   = 0x0441A000u;
static constexpr u32 kExpectedPdbAge        = 1u;
static constexpr u8  kExpectedPdbGuid[16]   = {
    0xE9, 0x1A, 0xEE, 0xBF, 0x77, 0xFC, 0x87, 0x40,
    0x83, 0x4E, 0x9C, 0xCE, 0x6D, 0x7D, 0x07, 0xCA
};

// EDriftPostStallManeuverability (verified from FEnumeratorParam array @ 0x02891910).
static constexpr u32 kPsm_None   = 0u;
static constexpr u32 kPsm_Cobra  = 1u;
static constexpr u32 kPsm_Kulbit = 2u;

// Unit conversion constant loaded into xmm6 inside 0x0081A140 (@ 0x02703924): 1.0f / 3.6f (km/h -> m/s).
static constexpr f32 kKmhToMs = 1.0f / 3.6f;

// Stock Ace Combat 7 max PSM entry speed in km/h (used when enabling PSM on a plane with 0.0 km/h).
static constexpr f32 kDefaultPsmSpeedKmh = 500.0f;

// APlayerPlane / IPlayerPlaneParamProvider offsets (verified @ 0x008106AD, 0x00811648, 0x0081A140).
static constexpr std::size_t kPlane_ParamSubobjOffset    = 0x0B40; // Secondary vtable 0x027199C0
static constexpr std::size_t kPlane_PlaneTypeID          = 0x0B48; // i32 PlaneID
static constexpr std::size_t kPlane_VtblIsPlayerCtrl     = 0x06A0; // bool (__fastcall*)(APlayerPlane*) -> 0x007F81B0

// FlightParam output struct filled by 0x0081A140 (verified @ 0x0081ACDF..0x0081ACEB, 0x0081AE21..0x0081AE28).
static constexpr std::size_t kFlightParam_PsmSpeedEndMs  = 0x0238; // f32 DriftPostStallManeuverSpeedEnd * (1/3.6)
static constexpr std::size_t kFlightParam_PsmAbility     = 0x0270; // u32 (uint8 zero-extended) EDriftPostStallManeuverability

// UEngine / UGameViewportClient / UWorld offsets for standalone vs online MP detection.
static constexpr std::size_t kEngine_GameViewport        = 0x0720; // UGameViewportClient* (verified @ 0x006058B5)
static constexpr std::size_t kViewport_VtblGetWorld      = 0x0138; // UWorld* (__fastcall*)(UGameViewportClient*) (@ 0x0060598F)
static constexpr std::size_t kWorld_NetDriver            = 0x0038; // UNetDriver* (verified via UHT @ 0x03836A78; non-null in online MP)

// EObjectFlags bits indicating teardown/invalid UObjects.
static constexpr u32 kRF_PendingKillOrDestroy = 0x00001000u | 0x00002000u | 0x00008000u | 0x00010000u;

namespace rva {
    // Single hooked function (zero overlap with TrueOrdnance, UnifiedTargetMnK, AutoSpw, CustomSPW, PlaneDisabler).
    // bool __fastcall GetFlightParam(void* paramSubobj, void* outFlightParam)
    // Secondary vtable 0x027199C0 slot +0x08; called each tick via 0x01CDD29F -> 0x01CDDD50 (@ 0x01CDDD91).
    static constexpr u32 APlayerPlane_GetFlightParam = 0x0081A140u; // 16 B RIP-independent prologue

    // Global engine pointer (never hooked).
    static constexpr u32 g_Engine = 0x03CBBC28u; // UEngine*
}

static_assert(rva::APlayerPlane_GetFlightParam + 16u <= kExpectedSizeOfImage, "GetFlightParam RVA within image");
static_assert(rva::g_Engine + sizeof(void*) <= kExpectedSizeOfImage, "g_Engine RVA within image");

// Exact 16-byte RIP-independent prologue of 0x0081A140.
static constexpr u8 kPrologue_GetFlightParam[16] = {
    0x48, 0x89, 0x74, 0x24, 0x10, // mov qword ptr [rsp+0x10], rsi
    0x57,                         // push rdi
    0x48, 0x83, 0xEC, 0x40,       // sub rsp, 0x40
    0x48, 0x8B, 0xF1,             // mov rsi, rcx
    0x48, 0x8B, 0xFA              // mov rdi, rdx
};

struct UObjectHeader {
    void** VTable;
    u32    ObjectFlags;
    i32    InternalIndex;
    void*  ClassPrivate;
};
static_assert(offsetof(UObjectHeader, ObjectFlags)  == 0x08, "UObjectHeader::ObjectFlags");
static_assert(offsetof(UObjectHeader, ClassPrivate) == 0x10, "UObjectHeader::ClassPrivate");

inline bool IsValidUObject(const UObjectHeader* obj) {
    return obj != nullptr
        && obj->VTable != nullptr
        && obj->ClassPrivate != nullptr
        && (obj->ObjectFlags & kRF_PendingKillOrDestroy) == 0;
}

// Returns true when TimeDateStamp and SizeOfImage match the supported Nov 2022 Ace7Game.exe build.
inline bool IsExpectedBuildPeInfo(u32 stamp, u32 sizeOfImage) {
    return stamp == kExpectedTimeDateStamp && sizeOfImage == kExpectedSizeOfImage;
}

// Reads TimeDateStamp and SizeOfImage from a bounded 64-bit PE header view.
inline bool ReadPe64ImageInfo(
    const u8* imageBase,
    std::size_t maxLen,
    u32* outStamp = nullptr,
    u32* outSizeOfImage = nullptr)
{
    if (!imageBase || maxLen < 0x40u || imageBase[0] != 'M' || imageBase[1] != 'Z') {
        return false;
    }
    u32 e_lfanew = 0;
    for (int i = 0; i < 4; ++i) {
        e_lfanew |= static_cast<u32>(imageBase[0x3C + i]) << (i * 8);
    }
    if (e_lfanew < 0x40u || e_lfanew > 0x1000u || static_cast<std::size_t>(e_lfanew) + 0x108u > maxLen) {
        return false;
    }
    const u8* nt = imageBase + e_lfanew;
    if (nt[0] != 'P' || nt[1] != 'E' || nt[2] != 0 || nt[3] != 0) {
        return false;
    }
    const u16 machine = static_cast<u16>(nt[4] | (static_cast<u16>(nt[5]) << 8));
    if (machine != 0x8664u) {
        return false;
    }
    u32 stamp = 0;
    for (int i = 0; i < 4; ++i) {
        stamp |= static_cast<u32>(nt[8 + i]) << (i * 8);
    }
    const u8* opt = nt + 24;
    const u16 optMagic = static_cast<u16>(opt[0] | (static_cast<u16>(opt[1]) << 8));
    if (optMagic != 0x020Bu) {
        return false;
    }
    u32 sizeOfImg = 0;
    for (int i = 0; i < 4; ++i) {
        sizeOfImg |= static_cast<u32>(opt[56 + i]) << (i * 8);
    }
    if (sizeOfImg < 0x1000u) {
        return false;
    }
    if (outStamp) {
        *outStamp = stamp;
    }
    if (outSizeOfImage) {
        *outSizeOfImage = sizeOfImg;
    }
    return true;
}

// Offline reference-image check: Steam Ace7Game.exe timestamp, SizeOfImage, and RSDS PDB GUID/age.
inline bool CheckPeIdentity(
    const u8* imageBase,
    std::size_t imageLen,
    u32* outStamp = nullptr,
    u32* outSizeOfImage = nullptr)
{
    if (!imageBase || imageLen < 0x100) {
        return false;
    }
    if (imageBase[0] != 'M' || imageBase[1] != 'Z') {
        return false;
    }
    u32 e_lfanew = 0;
    for (int i = 0; i < 4; ++i) {
        e_lfanew |= static_cast<u32>(imageBase[0x3C + i]) << (i * 8);
    }
    if (e_lfanew + 0x108 > imageLen) {
        return false;
    }
    const u8* nt = imageBase + e_lfanew;
    if (nt[0] != 'P' || nt[1] != 'E' || nt[2] != 0 || nt[3] != 0) {
        return false;
    }
    const u16 machine = static_cast<u16>(nt[4] | (static_cast<u16>(nt[5]) << 8));
    if (machine != 0x8664u) {
        return false;
    }
    u32 stamp = 0;
    for (int i = 0; i < 4; ++i) {
        stamp |= static_cast<u32>(nt[8 + i]) << (i * 8);
    }
    const u8* opt = nt + 24;
    const u16 optMagic = static_cast<u16>(opt[0] | (static_cast<u16>(opt[1]) << 8));
    if (optMagic != 0x020Bu) {
        return false;
    }
    u32 sizeOfImg = 0;
    for (int i = 0; i < 4; ++i) {
        sizeOfImg |= static_cast<u32>(opt[56 + i]) << (i * 8);
    }
    if (outStamp) {
        *outStamp = stamp;
    }
    if (outSizeOfImage) {
        *outSizeOfImage = sizeOfImg;
    }
    if (stamp != kExpectedTimeDateStamp || sizeOfImg != kExpectedSizeOfImage) {
        return false;
    }
    u32 numRvas = 0;
    for (int i = 0; i < 4; ++i) {
        numRvas |= static_cast<u32>(opt[108 + i]) << (i * 8);
    }
    if (numRvas <= 6) {
        return false;
    }
    u32 dbgRva = 0;
    u32 dbgSize = 0;
    for (int i = 0; i < 4; ++i) {
        dbgRva  |= static_cast<u32>(opt[160 + i]) << (i * 8);
        dbgSize |= static_cast<u32>(opt[164 + i]) << (i * 8);
    }
    if (!dbgRva || dbgSize < 28 || static_cast<std::size_t>(dbgRva) + dbgSize > imageLen) {
        return false;
    }
    const u32 count = dbgSize / 28;
    for (u32 idx = 0; idx < count; ++idx) {
        const u8* entry = imageBase + dbgRva + idx * 28;
        u32 type = 0;
        u32 szData = 0;
        u32 addrRaw = 0;
        for (int i = 0; i < 4; ++i) {
            type    |= static_cast<u32>(entry[12 + i]) << (i * 8);
            szData  |= static_cast<u32>(entry[16 + i]) << (i * 8);
            addrRaw |= static_cast<u32>(entry[20 + i]) << (i * 8);
        }
        if (type == 2 && szData >= 24 && static_cast<std::size_t>(addrRaw) + 24 <= imageLen) {
            const u8* cv = imageBase + addrRaw;
            if (cv[0] == 'R' && cv[1] == 'S' && cv[2] == 'D' && cv[3] == 'S') {
                bool guidOk = true;
                for (int i = 0; i < 16; ++i) {
                    if (cv[4 + i] != kExpectedPdbGuid[i]) {
                        guidOk = false;
                        break;
                    }
                }
                u32 age = 0;
                for (int i = 0; i < 4; ++i) {
                    age |= static_cast<u32>(cv[20 + i]) << (i * 8);
                }
                if (guidOk && age == kExpectedPdbAge) {
                    return true;
                }
            }
        }
    }
    return false;
}

} // namespace ac7

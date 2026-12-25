#pragma once

// UniversalPSM — Pure C++14 INI configuration parsing and PSM parameter computation.
// Zero Win32/UE4 dependencies so offline unit tests run standalone.

#include "ac7_offsets.h"

#include <cctype>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <sstream>
#include <string>

namespace upsm {

enum class PsmMode : ac7::u8 {
    Default  = 0, // Pass-through (stock aircraft PSM; MaxSpeed still applies to stock PSM planes if set)
    Disable  = 1, // Force None (0) & SpeedEnd = 0 on all aircraft
    Cobra    = 2, // Force Cobra (1) on all aircraft (stock speed or 500 km/h / 270 kt fallback)
    Kulbit   = 3, // Force Kulbit (2) on all aircraft (stock speed or 500 km/h / 270 kt fallback)
    CapCobra = 4, // Cap Kulbit (2) -> Cobra (1); keep None (0) and Cobra (1) as stock
};

static constexpr float kKnotsToKmh        = 1.852f;
static constexpr float kMphToKmh          = 1.609344f;
static constexpr float kMinCustomSpeedKmh = 50.0f;
static constexpr float kMaxCustomSpeedKmh = 100000.0f;
static constexpr float kUnlimitedSpeedKmh = 100000.0f; // Finite ~Mach 81 cap (~54,000 kt) — avoids FLT_MAX math issues

struct Config {
    PsmMode mode           = PsmMode::Default;
    float   maxSpeedKmh    = 0.0f;  // 0 = stock (or 500 km/h / 270 kt fallback when granting PSM)
    bool    unlimitedSpeed = false; // true = trigger PSM at any speed (uses kUnlimitedSpeedKmh)
    bool    verboseLogging = true;
    bool    hasOutdatedIni = false;
    std::string outdatedDetail;
};

struct PsmOutput {
    ac7::u32 ability;
    float    speedEndMs;
    bool     changed;
    bool     isUnlimited;
};

static constexpr ac7::u32 kConfigGenMask = 0x03FFFFFFu; // 26-bit generation counter

// Packs live PSM settings + generation counter into a single 64-bit word for tear-free atomic reads.
// Layout: [0..31] maxSpeedKmh float bits, [32..35] mode, [36] unlimited, [37] verbose, [38..63] gen.
inline ac7::u64 PackConfigSnapshot(const Config& cfg, ac7::u32 gen) {
    ac7::u32 speedBits = 0;
    std::memcpy(&speedBits, &cfg.maxSpeedKmh, sizeof(speedBits));
    const ac7::u64 modeBits   = static_cast<ac7::u64>(static_cast<ac7::u8>(cfg.mode) & 0x0Fu);
    const ac7::u64 unlimBit   = cfg.unlimitedSpeed ? 1ull : 0ull;
    const ac7::u64 verboseBit = cfg.verboseLogging ? 1ull : 0ull;
    const ac7::u64 genBits    = static_cast<ac7::u64>(gen & kConfigGenMask);
    return static_cast<ac7::u64>(speedBits)
        | (modeBits << 32)
        | (unlimBit << 36)
        | (verboseBit << 37)
        | (genBits << 38);
}

inline void UnpackConfigSnapshot(ac7::u64 packed, Config& outCfg, ac7::u32& outGen) {
    const ac7::u32 speedBits = static_cast<ac7::u32>(packed & 0xFFFFFFFFull);
    float speedKmh = 0.0f;
    std::memcpy(&speedKmh, &speedBits, sizeof(speedKmh));
    const ac7::u8 rawMode = static_cast<ac7::u8>((packed >> 32) & 0x0Fu);
    outCfg.mode           = (rawMode <= static_cast<ac7::u8>(PsmMode::CapCobra))
        ? static_cast<PsmMode>(rawMode)
        : PsmMode::Default;
    outCfg.maxSpeedKmh    = speedKmh;
    outCfg.unlimitedSpeed = (((packed >> 36) & 1ull) != 0ull);
    outCfg.verboseLogging = (((packed >> 37) & 1ull) != 0ull);
    outGen                = static_cast<ac7::u32>((packed >> 38) & kConfigGenMask);
}

inline const char* ModeToString(PsmMode m) {
    switch (m) {
        case PsmMode::Default:  return "default";
        case PsmMode::Disable:  return "disable";
        case PsmMode::Cobra:    return "cobra";
        case PsmMode::Kulbit:   return "kulbit";
        case PsmMode::CapCobra: return "cap_cobra";
        default:                return "default";
    }
}

inline const char* AbilityToString(ac7::u32 ability) {
    switch (ability) {
        case ac7::kPsm_None:   return "None";
        case ac7::kPsm_Cobra:  return "Cobra";
        case ac7::kPsm_Kulbit: return "Kulbit";
        default:               return "Unknown";
    }
}

inline ac7::i32 KmhToRoundedKnots(float kmh) {
    if (!std::isfinite(kmh) || kmh <= 0.0f) {
        return 0;
    }
    return static_cast<ac7::i32>(std::floor((kmh / kKnotsToKmh) + 0.5f));
}

inline std::string Trim(const std::string& s) {
    std::size_t a = 0;
    while (a < s.size() && std::isspace(static_cast<unsigned char>(s[a]))) {
        ++a;
    }
    std::size_t b = s.size();
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) {
        --b;
    }
    return s.substr(a, b - a);
}

inline std::string ToLowerAscii(const std::string& s) {
    std::string out = s;
    for (char& c : out) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return out;
}

inline std::string StripUtf8Bom(const std::string& s) {
    if (s.size() >= 3
        && static_cast<unsigned char>(s[0]) == 0xEF
        && static_cast<unsigned char>(s[1]) == 0xBB
        && static_cast<unsigned char>(s[2]) == 0xBF) {
        return s.substr(3);
    }
    return s;
}

inline std::string StripQuotes(const std::string& s) {
    if (s.size() >= 2 && ((s.front() == '"' && s.back() == '"') || (s.front() == '\'' && s.back() == '\''))) {
        return s.substr(1, s.size() - 2);
    }
    return s;
}

inline bool ParseBool(const std::string& raw, bool fallback) {
    const std::string v = ToLowerAscii(Trim(raw));
    if (v == "1" || v == "true" || v == "yes" || v == "on") {
        return true;
    }
    if (v == "0" || v == "false" || v == "no" || v == "off") {
        return false;
    }
    return fallback;
}

inline PsmMode ParseMode(const std::string& raw, PsmMode fallback, bool* outValid = nullptr) {
    const std::string v = ToLowerAscii(Trim(StripQuotes(raw)));
    if (outValid) {
        *outValid = true;
    }
    if (v == "default" || v == "stock" || v == "off" || v == "0") {
        return PsmMode::Default;
    }
    if (v == "disable" || v == "disabled" || v == "none" || v == "no_psm" || v == "nopsm") {
        return PsmMode::Disable;
    }
    if (v == "cobra" || v == "1") {
        return PsmMode::Cobra;
    }
    if (v == "kulbit" || v == "enable" || v == "enabled" || v == "all" || v == "full" || v == "2") {
        return PsmMode::Kulbit;
    }
    if (v == "cap_cobra" || v == "capcobra" || v == "cap" || v == "limit_cobra") {
        return PsmMode::CapCobra;
    }
    if (outValid) {
        *outValid = false;
    }
    return fallback;
}

inline float ClampMaxSpeedKmh(float v) {
    if (!std::isfinite(v) || v <= 0.0f) {
        return 0.0f;
    }
    if (v < kMinCustomSpeedKmh) {
        return kMinCustomSpeedKmh;
    }
    if (v > kMaxCustomSpeedKmh) {
        return kMaxCustomSpeedKmh;
    }
    return v;
}

// Parses a MaxSpeed value into km/h + unlimited flag.
// Supports:
//   - "0", "default", "stock", "auto"                    -> stock / 500 km/h (270 kt) fallback
//   - "unlimited", "any", "all", "inf", "max", "nolimit", "-1" -> unlimited (any speed)
//   - "<num>"                                            -> km/h (or knots if defaultUnitIsKnots=true)
//   - "<num>kmh" / "<num>km/h" / "<num>kph"              -> km/h
//   - "<num>kt" / "<num>kts" / "<num>knot" / "<num>knots"-> knots (x 1.852 -> km/h)
//   - "<num>mph"                                         -> mph   (x 1.609344 -> km/h)
inline bool ParseSpeedSpec(
    const std::string& raw,
    bool defaultUnitIsKnots,
    float& ioMaxSpeedKmh,
    bool& ioUnlimited)
{
    const std::string s = ToLowerAscii(Trim(StripQuotes(raw)));
    if (s.empty()) {
        return false;
    }
    if (s == "default" || s == "stock" || s == "auto") {
        ioMaxSpeedKmh = 0.0f;
        ioUnlimited   = false;
        return true;
    }
    if (s == "unlimited" || s == "unlim" || s == "any" || s == "all"
        || s == "inf" || s == "infinite" || s == "max" || s == "nolimit" || s == "no_limit")
    {
        ioMaxSpeedKmh = 0.0f;
        ioUnlimited   = true;
        return true;
    }

    char* end = nullptr;
    const float v = std::strtof(s.c_str(), &end);
    if (!end || end == s.c_str() || !std::isfinite(v)) {
        return false;
    }
    const std::string unit = Trim(std::string(end));

    float scale = defaultUnitIsKnots ? kKnotsToKmh : 1.0f;
    if (unit.empty()) {
        // Use key's default unit (km/h for MaxSpeed/MaxSpeedKmh, knots for MaxSpeedKnots).
    } else if (unit == "kmh" || unit == "km/h" || unit == "kph" || unit == "kmph") {
        scale = 1.0f;
    } else if (unit == "kt" || unit == "kts" || unit == "knot" || unit == "knots" || unit == "kn") {
        scale = kKnotsToKmh;
    } else if (unit == "mph") {
        scale = kMphToKmh;
    } else {
        return false;
    }

    if (v < 0.0f) {
        // Negative value (e.g. -1) acts as shorthand for unlimited.
        if (unit.empty() && std::fabs(v + 1.0f) < 1e-4f) {
            ioMaxSpeedKmh = 0.0f;
            ioUnlimited   = true;
            return true;
        }
        ioMaxSpeedKmh = 0.0f;
        ioUnlimited   = false;
        return true;
    }
    if (v == 0.0f) {
        ioMaxSpeedKmh = 0.0f;
        ioUnlimited   = false;
        return true;
    }
    ioMaxSpeedKmh = ClampMaxSpeedKmh(v * scale);
    ioUnlimited   = false;
    return true;
}

inline Config ParseIniText(
    const std::string& text,
    bool* outSawInvalidMode = nullptr,
    bool* outSawInvalidSpeed = nullptr)
{
    Config cfg;
    if (outSawInvalidMode) {
        *outSawInvalidMode = false;
    }
    if (outSawInvalidSpeed) {
        *outSawInvalidSpeed = false;
    }
    std::istringstream iss(text);
    std::string line;
    std::string section;
    bool first = true;
    while (std::getline(iss, line)) {
        if (first) {
            line = StripUtf8Bom(line);
            first = false;
        }
        const std::size_t cpos = line.find_first_of(";#");
        if (cpos != std::string::npos) {
            line.erase(cpos);
        }
        line = Trim(line);
        if (line.empty()) {
            continue;
        }
        if (line.front() == '[' && line.back() == ']') {
            section = ToLowerAscii(Trim(line.substr(1, line.size() - 2)));
            continue;
        }
        if (!section.empty() && section != "general") {
            continue;
        }
        const std::size_t eq = line.find('=');
        if (eq == std::string::npos) {
            continue;
        }
        const std::string key = ToLowerAscii(Trim(line.substr(0, eq)));
        const std::string val = Trim(StripQuotes(Trim(line.substr(eq + 1))));
        if (key == "mode" || key == "psmmode") {
            bool ok = true;
            cfg.mode = ParseMode(val, cfg.mode, &ok);
            if (!ok && outSawInvalidMode) {
                *outSawInvalidMode = true;
            }
        } else if (key == "maxspeed" || key == "psmmaxspeed" || key == "maxspeedkmh" || key == "psmmaxspeedkmh") {
            if (!ParseSpeedSpec(val, false, cfg.maxSpeedKmh, cfg.unlimitedSpeed) && outSawInvalidSpeed) {
                *outSawInvalidSpeed = true;
            }
        } else if (key == "maxspeedknots" || key == "maxspeedkt" || key == "psmmaxspeedknots" || key == "psmmaxspeedkt") {
            if (!ParseSpeedSpec(val, true, cfg.maxSpeedKmh, cfg.unlimitedSpeed) && outSawInvalidSpeed) {
                *outSawInvalidSpeed = true;
            }
        } else if (key == "verboselog") {
            cfg.verboseLogging = ParseBool(val, cfg.verboseLogging);
        } else if (key == "verboselogging") {
            cfg.hasOutdatedIni = true;
            if (!cfg.outdatedDetail.empty()) {
                cfg.outdatedDetail += ", ";
            }
            cfg.outdatedDetail += "VerboseLogging (renamed to VerboseLog)";
        }
    }
    return cfg;
}

inline PsmOutput ComputePsmOutput(const Config& cfg, ac7::u32 origAbility, float origSpeedMs) {
    ac7::u32 newAbility  = origAbility;
    float    newSpeedMs  = origSpeedMs;
    bool     isUnlimited = false;

    const bool  hasSpeedOverride = cfg.unlimitedSpeed || (cfg.maxSpeedKmh > 0.0f);
    const float overrideMs = cfg.unlimitedSpeed
        ? (kUnlimitedSpeedKmh * ac7::kKmhToMs)
        : ((cfg.maxSpeedKmh > 0.0f) ? (ClampMaxSpeedKmh(cfg.maxSpeedKmh) * ac7::kKmhToMs) : 0.0f);
    const float defaultMs = ac7::kDefaultPsmSpeedKmh * ac7::kKmhToMs;

    switch (cfg.mode) {
        case PsmMode::Default:
            if (origAbility != ac7::kPsm_None && hasSpeedOverride) {
                newSpeedMs  = overrideMs;
                isUnlimited = cfg.unlimitedSpeed;
            }
            break;

        case PsmMode::Disable:
            newAbility  = ac7::kPsm_None;
            newSpeedMs  = 0.0f;
            isUnlimited = false;
            break;

        case PsmMode::Cobra:
            newAbility = ac7::kPsm_Cobra;
            if (hasSpeedOverride) {
                newSpeedMs  = overrideMs;
                isUnlimited = cfg.unlimitedSpeed;
            } else if (!(origSpeedMs > 0.0f)) {
                newSpeedMs = defaultMs;
            }
            break;

        case PsmMode::Kulbit:
            newAbility = ac7::kPsm_Kulbit;
            if (hasSpeedOverride) {
                newSpeedMs  = overrideMs;
                isUnlimited = cfg.unlimitedSpeed;
            } else if (!(origSpeedMs > 0.0f)) {
                newSpeedMs = defaultMs;
            }
            break;

        case PsmMode::CapCobra:
            if (origAbility > ac7::kPsm_Cobra) {
                newAbility = ac7::kPsm_Cobra;
            }
            if (newAbility != ac7::kPsm_None && hasSpeedOverride) {
                newSpeedMs  = overrideMs;
                isUnlimited = cfg.unlimitedSpeed;
            }
            break;
    }

    const bool abilityDiff = (newAbility != origAbility);
    const bool speedDiff   = (std::fabs(newSpeedMs - origSpeedMs) > 1e-3f);
    return PsmOutput{ newAbility, newSpeedMs, abilityDiff || speedDiff, isUnlimited };
}

} // namespace upsm

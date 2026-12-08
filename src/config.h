#pragma once

// UniversalPSM — Pure C++14 INI configuration parsing and PSM parameter computation.
// Zero Win32/UE4 dependencies so offline unit tests run standalone.

#include "ac7_offsets.h"

#include <cctype>
#include <cmath>
#include <cstdlib>
#include <sstream>
#include <string>

namespace upsm {

enum class PsmMode : ac7::u8 {
    Default  = 0, // Pass-through (stock aircraft PSM; MaxSpeedKmh still applies if > 0)
    Disable  = 1, // Force None (0) & SpeedEnd = 0 on all aircraft
    Cobra    = 2, // Force Cobra (1) on all aircraft (stock speed or 500 km/h fallback)
    Kulbit   = 3, // Force Kulbit (2) on all aircraft (stock speed or 500 km/h fallback)
    CapCobra = 4, // Cap Kulbit (2) -> Cobra (1); keep None (0) and Cobra (1) as stock
};

static constexpr float kMinCustomSpeedKmh = 50.0f;
static constexpr float kMaxCustomSpeedKmh = 10000.0f;

struct Config {
    PsmMode mode           = PsmMode::Default;
    float   maxSpeedKmh    = 0.0f; // 0 = stock (or 500 km/h when granting PSM to a non-PSM jet)
    bool    verboseLogging = true;
};

struct PsmOutput {
    ac7::u32 ability;
    float    speedEndMs;
    bool     changed;
};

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

inline float ParseSpeedKmh(const std::string& raw, float fallback) {
    const std::string s = Trim(StripQuotes(raw));
    if (s.empty()) {
        return fallback;
    }
    char* end = nullptr;
    const float v = std::strtof(s.c_str(), &end);
    if (!end || *end != '\0' || !std::isfinite(v)) {
        return fallback;
    }
    return ClampMaxSpeedKmh(v);
}

inline Config ParseIniText(const std::string& text, bool* outSawInvalidMode = nullptr) {
    Config cfg;
    if (outSawInvalidMode) {
        *outSawInvalidMode = false;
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
        } else if (key == "maxspeedkmh" || key == "psmmaxspeedkmh") {
            cfg.maxSpeedKmh = ParseSpeedKmh(val, cfg.maxSpeedKmh);
        } else if (key == "verboselogging" || key == "verboselog") {
            cfg.verboseLogging = ParseBool(val, cfg.verboseLogging);
        }
    }
    return cfg;
}

inline PsmOutput ComputePsmOutput(const Config& cfg, ac7::u32 origAbility, float origSpeedMs) {
    ac7::u32 newAbility = origAbility;
    float    newSpeedMs = origSpeedMs;

    const float customMs  = (cfg.maxSpeedKmh > 0.0f) ? (ClampMaxSpeedKmh(cfg.maxSpeedKmh) * ac7::kKmhToMs) : 0.0f;
    const float defaultMs = ac7::kDefaultPsmSpeedKmh * ac7::kKmhToMs;

    switch (cfg.mode) {
        case PsmMode::Default:
            if (origAbility != ac7::kPsm_None && customMs > 0.0f) {
                newSpeedMs = customMs;
            }
            break;

        case PsmMode::Disable:
            newAbility = ac7::kPsm_None;
            newSpeedMs = 0.0f;
            break;

        case PsmMode::Cobra:
            newAbility = ac7::kPsm_Cobra;
            if (customMs > 0.0f) {
                newSpeedMs = customMs;
            } else if (!(origSpeedMs > 0.0f)) {
                newSpeedMs = defaultMs;
            }
            break;

        case PsmMode::Kulbit:
            newAbility = ac7::kPsm_Kulbit;
            if (customMs > 0.0f) {
                newSpeedMs = customMs;
            } else if (!(origSpeedMs > 0.0f)) {
                newSpeedMs = defaultMs;
            }
            break;

        case PsmMode::CapCobra:
            if (origAbility > ac7::kPsm_Cobra) {
                newAbility = ac7::kPsm_Cobra;
            }
            if (newAbility != ac7::kPsm_None && customMs > 0.0f) {
                newSpeedMs = customMs;
            }
            break;
    }

    const bool abilityDiff = (newAbility != origAbility);
    const bool speedDiff   = (std::fabs(newSpeedMs - origSpeedMs) > 1e-3f);
    return PsmOutput{ newAbility, newSpeedMs, abilityDiff || speedDiff };
}

} // namespace upsm

// Offline unit & reference-image verification suite for UniversalPSM.

#include "../src/ac7_offsets.h"
#include "../src/config.h"
#include "../src/trampoline.h"
#ifdef AC7_ENABLE_PORTABLE
#include "../src/psm_resolver.h"
#include "../src/portable/trampoline_v2.h"
#endif

#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <limits>
#include <vector>

namespace {

int g_Failures = 0;

void Check(bool cond, const char* expr, int line) {
    if (!cond) {
        std::fprintf(stderr, "[FAIL] line %d: %s\n", line, expr);
        ++g_Failures;
    }
}

#define CHECK(x) Check((x), #x, __LINE__)

bool Near(float a, float b, float eps = 1e-3f) {
    return std::fabs(a - b) <= eps;
}

void TestModeAndSpeedParsing() {
    bool ok = false;
    CHECK(upsm::ParseMode("default", upsm::PsmMode::Disable, &ok) == upsm::PsmMode::Default && ok);
    CHECK(upsm::ParseMode("STOCK", upsm::PsmMode::Disable, &ok) == upsm::PsmMode::Default && ok);
    CHECK(upsm::ParseMode("off", upsm::PsmMode::Disable, &ok) == upsm::PsmMode::Default && ok);
    CHECK(upsm::ParseMode("0", upsm::PsmMode::Disable, &ok) == upsm::PsmMode::Default && ok);

    CHECK(upsm::ParseMode("disable", upsm::PsmMode::Default, &ok) == upsm::PsmMode::Disable && ok);
    CHECK(upsm::ParseMode("none", upsm::PsmMode::Default, &ok) == upsm::PsmMode::Disable && ok);
    CHECK(upsm::ParseMode("no_psm", upsm::PsmMode::Default, &ok) == upsm::PsmMode::Disable && ok);
    CHECK(upsm::ParseMode("nopsm", upsm::PsmMode::Default, &ok) == upsm::PsmMode::Disable && ok);

    CHECK(upsm::ParseMode("cobra", upsm::PsmMode::Default, &ok) == upsm::PsmMode::Cobra && ok);
    CHECK(upsm::ParseMode("1", upsm::PsmMode::Default, &ok) == upsm::PsmMode::Cobra && ok);

    CHECK(upsm::ParseMode("kulbit", upsm::PsmMode::Default, &ok) == upsm::PsmMode::Kulbit && ok);
    CHECK(upsm::ParseMode("ENABLE", upsm::PsmMode::Default, &ok) == upsm::PsmMode::Kulbit && ok);
    CHECK(upsm::ParseMode("all", upsm::PsmMode::Default, &ok) == upsm::PsmMode::Kulbit && ok);
    CHECK(upsm::ParseMode("full", upsm::PsmMode::Default, &ok) == upsm::PsmMode::Kulbit && ok);
    CHECK(upsm::ParseMode("2", upsm::PsmMode::Default, &ok) == upsm::PsmMode::Kulbit && ok);

    CHECK(upsm::ParseMode("cap_cobra", upsm::PsmMode::Default, &ok) == upsm::PsmMode::CapCobra && ok);
    CHECK(upsm::ParseMode("capcobra", upsm::PsmMode::Default, &ok) == upsm::PsmMode::CapCobra && ok);
    CHECK(upsm::ParseMode("cap", upsm::PsmMode::Default, &ok) == upsm::PsmMode::CapCobra && ok);

    CHECK(upsm::ParseMode("bogus", upsm::PsmMode::Cobra, &ok) == upsm::PsmMode::Cobra && !ok);
    CHECK(upsm::ParseMode("", upsm::PsmMode::Default, &ok) == upsm::PsmMode::Default && !ok);

    // Speed clamping, unlimited keywords, unit suffixes (kmh/kt/mph), and knots helper.
    CHECK(Near(upsm::ClampMaxSpeedKmh(0.0f), 0.0f));
    CHECK(Near(upsm::ClampMaxSpeedKmh(-100.0f), 0.0f));
    CHECK(Near(upsm::ClampMaxSpeedKmh(10.0f), upsm::kMinCustomSpeedKmh));
    CHECK(Near(upsm::ClampMaxSpeedKmh(500.0f), 500.0f));
    CHECK(Near(upsm::ClampMaxSpeedKmh(999999.0f), upsm::kMaxCustomSpeedKmh));
    CHECK(Near(upsm::ClampMaxSpeedKmh(std::numeric_limits<float>::quiet_NaN()), 0.0f));
    CHECK(Near(upsm::ClampMaxSpeedKmh(std::numeric_limits<float>::infinity()), 0.0f));

    CHECK(upsm::KmhToRoundedKnots(0.0f) == 0);
    CHECK(upsm::KmhToRoundedKnots(500.0f) == 270);
    CHECK(upsm::KmhToRoundedKnots(1852.0f) == 1000);
    CHECK(upsm::KmhToRoundedKnots(3000.0f) == 1620);

    float spd = 0.0f;
    bool unlim = false;
    CHECK(upsm::ParseSpeedSpec("3000", false, spd, unlim) && Near(spd, 3000.0f) && !unlim);
    CHECK(upsm::ParseSpeedSpec("500kmh", false, spd, unlim) && Near(spd, 500.0f) && !unlim);
    CHECK(upsm::ParseSpeedSpec("1200 km/h", false, spd, unlim) && Near(spd, 1200.0f) && !unlim);
    CHECK(upsm::ParseSpeedSpec("270kt", false, spd, unlim) && Near(spd, 270.0f * 1.852f, 0.05f) && !unlim);
    CHECK(upsm::ParseSpeedSpec("500 knots", false, spd, unlim) && Near(spd, 926.0f, 0.05f) && !unlim);
    CHECK(upsm::ParseSpeedSpec("300", true, spd, unlim) && Near(spd, 300.0f * 1.852f, 0.05f) && !unlim);
    CHECK(upsm::ParseSpeedSpec("500kmh", true, spd, unlim) && Near(spd, 500.0f) && !unlim);
    CHECK(upsm::ParseSpeedSpec("310mph", false, spd, unlim) && Near(spd, 310.0f * 1.609344f, 0.05f) && !unlim);
    CHECK(upsm::ParseSpeedSpec("unlimited", false, spd, unlim) && unlim && Near(spd, 0.0f));
    CHECK(upsm::ParseSpeedSpec("ANY", false, spd, unlim) && unlim);
    CHECK(upsm::ParseSpeedSpec("-1", false, spd, unlim) && unlim);
    CHECK(upsm::ParseSpeedSpec("default", false, spd, unlim) && !unlim && Near(spd, 0.0f));
    CHECK(upsm::ParseSpeedSpec("0", false, spd, unlim) && !unlim && Near(spd, 0.0f));
    spd = 777.0f;
    unlim = false;
    CHECK(!upsm::ParseSpeedSpec("abc", false, spd, unlim) && Near(spd, 777.0f) && !unlim);
    CHECK(!upsm::ParseSpeedSpec("500parsec", false, spd, unlim) && Near(spd, 777.0f) && !unlim);

    // INI parser (BOM, comments, quotes, MaxSpeed / MaxSpeedKmh / MaxSpeedKnots, invalid warnings).
    bool badMode = false;
    bool badSpeed = false;
    const std::string ini =
        "\xEF\xBB\xBF; header\n"
        "[General]\n"
        "Mode = \"kulbit\" ; enable all\n"
        "MaxSpeed = 650kt # knots suffix\n"
        "VerboseLog = 0\n"
        "[Other]\n"
        "Mode = disable\n";
    upsm::Config c = upsm::ParseIniText(ini, &badMode, &badSpeed);
    CHECK(!badMode && !badSpeed);
    CHECK(c.mode == upsm::PsmMode::Kulbit);
    CHECK(!c.unlimitedSpeed && Near(c.maxSpeedKmh, 650.0f * 1.852f, 0.05f));
    CHECK(!c.verboseLogging);
    CHECK(!c.hasOutdatedIni);

    // Clean break: legacy VerboseLogging warns and leaves verboseLogging at default.
    upsm::Config cLegacy = upsm::ParseIniText("[General]\nVerboseLogging = 0\n", &badMode, &badSpeed);
    CHECK(cLegacy.verboseLogging && cLegacy.hasOutdatedIni);

    // Legacy MaxSpeedKmh + MaxSpeedKnots + unlimited.
    upsm::Config cKmh = upsm::ParseIniText("[General]\nMaxSpeedKmh = 1200\n", &badMode, &badSpeed);
    CHECK(!badMode && !badSpeed && !cKmh.unlimitedSpeed && Near(cKmh.maxSpeedKmh, 1200.0f));
    upsm::Config cKt = upsm::ParseIniText("[General]\nMaxSpeedKnots = 1000\n", &badMode, &badSpeed);
    CHECK(!badMode && !badSpeed && !cKt.unlimitedSpeed && Near(cKt.maxSpeedKmh, 1852.0f, 0.05f));
    upsm::Config cUnlim = upsm::ParseIniText("[General]\nMode = kulbit\nMaxSpeed = unlimited\n", &badMode, &badSpeed);
    CHECK(!badMode && !badSpeed && cUnlim.unlimitedSpeed);

    upsm::Config cBad = upsm::ParseIniText("[General]\nMode = invalid_val\nMaxSpeed = fast\n", &badMode, &badSpeed);
    CHECK(badMode && badSpeed);
    CHECK(cBad.mode == upsm::PsmMode::Default && !cBad.unlimitedSpeed && Near(cBad.maxSpeedKmh, 0.0f));

    std::printf("[PASS] ModeAndSpeedParsing\n");
}

void TestComputePsmOutput() {
    const float ms500  = 500.0f * ac7::kKmhToMs;
    const float ms3000 = 3000.0f * ac7::kKmhToMs;
    const float ms900  = 900.0f * ac7::kKmhToMs;

    // 1. Default mode with MaxSpeedKmh = 0: pure pass-through.
    upsm::Config cfg;
    auto r = upsm::ComputePsmOutput(cfg, ac7::kPsm_None, 0.0f);
    CHECK(r.ability == ac7::kPsm_None && Near(r.speedEndMs, 0.0f) && !r.changed);
    r = upsm::ComputePsmOutput(cfg, ac7::kPsm_Cobra, ms500);
    CHECK(r.ability == ac7::kPsm_Cobra && Near(r.speedEndMs, ms500) && !r.changed);
    r = upsm::ComputePsmOutput(cfg, ac7::kPsm_Kulbit, ms3000);
    CHECK(r.ability == ac7::kPsm_Kulbit && Near(r.speedEndMs, ms3000) && !r.changed);

    // 1b. Default mode with MaxSpeedKmh = 900: overrides speed ONLY on stock PSM planes.
    cfg.maxSpeedKmh = 900.0f;
    r = upsm::ComputePsmOutput(cfg, ac7::kPsm_None, 0.0f);
    CHECK(r.ability == ac7::kPsm_None && Near(r.speedEndMs, 0.0f) && !r.changed);
    r = upsm::ComputePsmOutput(cfg, ac7::kPsm_Kulbit, ms500);
    CHECK(r.ability == ac7::kPsm_Kulbit && Near(r.speedEndMs, ms900) && r.changed);

    // 2. Disable mode: zeroes both ability & speed even if MaxSpeedKmh is set.
    cfg.mode = upsm::PsmMode::Disable;
    r = upsm::ComputePsmOutput(cfg, ac7::kPsm_Kulbit, ms500);
    CHECK(r.ability == ac7::kPsm_None && Near(r.speedEndMs, 0.0f) && r.changed);
    r = upsm::ComputePsmOutput(cfg, ac7::kPsm_Cobra, ms500);
    CHECK(r.ability == ac7::kPsm_None && Near(r.speedEndMs, 0.0f) && r.changed);
    r = upsm::ComputePsmOutput(cfg, ac7::kPsm_None, 0.0f);
    CHECK(r.ability == ac7::kPsm_None && Near(r.speedEndMs, 0.0f) && !r.changed);

    // 3. Cobra mode: grants Cobra + 500 km/h fallback when stock speed is 0; preserves stock > 0.
    cfg.mode = upsm::PsmMode::Cobra;
    cfg.maxSpeedKmh = 0.0f;
    r = upsm::ComputePsmOutput(cfg, ac7::kPsm_None, 0.0f);
    CHECK(r.ability == ac7::kPsm_Cobra && Near(r.speedEndMs, ms500) && r.changed);
    r = upsm::ComputePsmOutput(cfg, ac7::kPsm_Kulbit, ms3000);
    CHECK(r.ability == ac7::kPsm_Cobra && Near(r.speedEndMs, ms3000) && r.changed);
    r = upsm::ComputePsmOutput(cfg, ac7::kPsm_Cobra, ms500);
    CHECK(r.ability == ac7::kPsm_Cobra && Near(r.speedEndMs, ms500) && !r.changed);

    // 4. Kulbit mode: grants Kulbit + 500 km/h fallback when stock speed is 0, or custom speed.
    cfg.mode = upsm::PsmMode::Kulbit;
    cfg.maxSpeedKmh = 0.0f;
    r = upsm::ComputePsmOutput(cfg, ac7::kPsm_None, 0.0f);
    CHECK(r.ability == ac7::kPsm_Kulbit && Near(r.speedEndMs, ms500) && r.changed);
    r = upsm::ComputePsmOutput(cfg, ac7::kPsm_Cobra, ms500);
    CHECK(r.ability == ac7::kPsm_Kulbit && Near(r.speedEndMs, ms500) && r.changed);
    r = upsm::ComputePsmOutput(cfg, ac7::kPsm_Kulbit, ms3000);
    CHECK(r.ability == ac7::kPsm_Kulbit && Near(r.speedEndMs, ms3000) && !r.changed);
    cfg.maxSpeedKmh = 900.0f;
    r = upsm::ComputePsmOutput(cfg, ac7::kPsm_Kulbit, ms3000);
    CHECK(r.ability == ac7::kPsm_Kulbit && Near(r.speedEndMs, ms900) && r.changed);

    // 5. CapCobra mode: lowers Kulbit -> Cobra, leaves None & Cobra alone.
    cfg.mode = upsm::PsmMode::CapCobra;
    cfg.maxSpeedKmh = 0.0f;
    r = upsm::ComputePsmOutput(cfg, ac7::kPsm_None, 0.0f);
    CHECK(r.ability == ac7::kPsm_None && Near(r.speedEndMs, 0.0f) && !r.changed);
    r = upsm::ComputePsmOutput(cfg, ac7::kPsm_Cobra, ms500);
    CHECK(r.ability == ac7::kPsm_Cobra && Near(r.speedEndMs, ms500) && !r.changed);
    r = upsm::ComputePsmOutput(cfg, ac7::kPsm_Kulbit, ms500);
    CHECK(r.ability == ac7::kPsm_Cobra && Near(r.speedEndMs, ms500) && r.changed && !r.isUnlimited);

    // 6. Unlimited speed mode across Default, Disable, and Kulbit.
    const float msUnlim = upsm::kUnlimitedSpeedKmh * ac7::kKmhToMs;
    cfg.unlimitedSpeed = true;
    cfg.maxSpeedKmh = 0.0f;
    cfg.mode = upsm::PsmMode::Default;
    r = upsm::ComputePsmOutput(cfg, ac7::kPsm_None, 0.0f);
    CHECK(r.ability == ac7::kPsm_None && !r.changed && !r.isUnlimited);
    r = upsm::ComputePsmOutput(cfg, ac7::kPsm_Cobra, ms500);
    CHECK(r.ability == ac7::kPsm_Cobra && Near(r.speedEndMs, msUnlim, 1.0f) && r.changed && r.isUnlimited);

    cfg.mode = upsm::PsmMode::Kulbit;
    r = upsm::ComputePsmOutput(cfg, ac7::kPsm_None, 0.0f);
    CHECK(r.ability == ac7::kPsm_Kulbit && Near(r.speedEndMs, msUnlim, 1.0f) && r.changed && r.isUnlimited);

    cfg.mode = upsm::PsmMode::Disable;
    r = upsm::ComputePsmOutput(cfg, ac7::kPsm_Kulbit, ms500);
    CHECK(r.ability == ac7::kPsm_None && Near(r.speedEndMs, 0.0f) && r.changed && !r.isUnlimited);

    std::printf("[PASS] ComputePsmOutput\n");
}

void TestAtomicConfigSnapshot() {
    const upsm::PsmMode modes[] = {
        upsm::PsmMode::Default,
        upsm::PsmMode::Disable,
        upsm::PsmMode::Cobra,
        upsm::PsmMode::Kulbit,
        upsm::PsmMode::CapCobra,
    };
    const float speeds[] = { 0.0f, 500.0f, 1203.8f, upsm::kMaxCustomSpeedKmh };
    const ac7::u32 gens[] = { 1u, 42u, upsm::kConfigGenMask };

    for (upsm::PsmMode m : modes) {
        for (float spd : speeds) {
            for (int unlim = 0; unlim <= 1; ++unlim) {
                for (int verb = 0; verb <= 1; ++verb) {
                    for (ac7::u32 gen : gens) {
                        upsm::Config in;
                        in.mode = m;
                        in.maxSpeedKmh = spd;
                        in.unlimitedSpeed = (unlim != 0);
                        in.verboseLogging = (verb != 0);

                        const ac7::u64 packed = upsm::PackConfigSnapshot(in, gen);
                        upsm::Config out;
                        ac7::u32 outGen = 0u;
                        upsm::UnpackConfigSnapshot(packed, out, outGen);

                        CHECK(out.mode == in.mode);
                        CHECK(Near(out.maxSpeedKmh, in.maxSpeedKmh, 1e-5f));
                        CHECK(out.unlimitedSpeed == in.unlimitedSpeed);
                        CHECK(out.verboseLogging == in.verboseLogging);
                        CHECK(outGen == gen);
                    }
                }
            }
        }
    }

    // Out-of-range mode nibble falls back safely to PsmMode::Default.
    const ac7::u64 badModeSnap = (0xFull << 32) | (7ull << 38);
    upsm::Config badOut;
    badOut.mode = upsm::PsmMode::Kulbit;
    ac7::u32 badGen = 0u;
    upsm::UnpackConfigSnapshot(badModeSnap, badOut, badGen);
    CHECK(badOut.mode == upsm::PsmMode::Default);
    CHECK(badGen == 7u);

    std::printf("[PASS] AtomicConfigSnapshot\n");
}

void WriteLe16(std::vector<ac7::u8>& buf, std::size_t off, ac7::u16 v) {
    buf[off + 0] = static_cast<ac7::u8>(v & 0xFFu);
    buf[off + 1] = static_cast<ac7::u8>((v >> 8) & 0xFFu);
}

void WriteLe32(std::vector<ac7::u8>& buf, std::size_t off, ac7::u32 v) {
    buf[off + 0] = static_cast<ac7::u8>(v & 0xFFu);
    buf[off + 1] = static_cast<ac7::u8>((v >> 8) & 0xFFu);
    buf[off + 2] = static_cast<ac7::u8>((v >> 16) & 0xFFu);
    buf[off + 3] = static_cast<ac7::u8>((v >> 24) & 0xFFu);
}

void TestPeBuildCheck() {
    std::vector<ac7::u8> pe(0x200u, 0u);
    pe[0] = 'M';
    pe[1] = 'Z';
    const std::size_t lfanew = 0x80u;
    WriteLe32(pe, 0x3Cu, static_cast<ac7::u32>(lfanew));
    pe[lfanew + 0] = 'P';
    pe[lfanew + 1] = 'E';
    WriteLe16(pe, lfanew + 4u, 0x8664u);
    WriteLe32(pe, lfanew + 8u, ac7::kExpectedTimeDateStamp);
    WriteLe16(pe, lfanew + 24u, 0x020Bu);
    WriteLe32(pe, lfanew + 24u + 56u, ac7::kExpectedSizeOfImage);

    ac7::u32 stamp = 0;
    ac7::u32 soi = 0;
    CHECK(ac7::ReadPe64ImageInfo(pe.data(), pe.size(), &stamp, &soi));
    CHECK(ac7::IsExpectedBuildPeInfo(stamp, soi));

    // Truncated buffer must fail cleanly.
    CHECK(!ac7::ReadPe64ImageInfo(pe.data(), lfanew + 0x100u, &stamp, &soi));
    CHECK(!ac7::ReadPe64ImageInfo(pe.data(), 0x20u, &stamp, &soi));

    // Wrong TimeDateStamp or SizeOfImage fails build check.
    std::vector<ac7::u8> badStamp = pe;
    WriteLe32(badStamp, lfanew + 8u, ac7::kExpectedTimeDateStamp ^ 1u);
    CHECK(ac7::ReadPe64ImageInfo(badStamp.data(), badStamp.size(), &stamp, &soi));
    CHECK(!ac7::IsExpectedBuildPeInfo(stamp, soi));

    std::vector<ac7::u8> badSoi = pe;
    WriteLe32(badSoi, lfanew + 24u + 56u, ac7::kExpectedSizeOfImage - 0x1000u);
    CHECK(ac7::ReadPe64ImageInfo(badSoi.data(), badSoi.size(), &stamp, &soi));
    CHECK(!ac7::IsExpectedBuildPeInfo(stamp, soi));

    // 32-bit machine / PE32 optional header rejected by ReadPe64ImageInfo.
    std::vector<ac7::u8> x86 = pe;
    WriteLe16(x86, lfanew + 4u, 0x014Cu);
    CHECK(!ac7::ReadPe64ImageInfo(x86.data(), x86.size(), &stamp, &soi));

    std::vector<ac7::u8> pe32 = pe;
    WriteLe16(pe32, lfanew + 24u, 0x010Bu);
    CHECK(!ac7::ReadPe64ImageInfo(pe32.data(), pe32.size(), &stamp, &soi));

    std::printf("[PASS] PeBuildCheck\n");
}

void TestTrampolineWx() {
    auto* fakeTarget = static_cast<ac7::u8*>(
        ::VirtualAlloc(nullptr, 4096, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
    CHECK(fakeTarget != nullptr);
    if (!fakeTarget) {
        return;
    }
    std::memcpy(fakeTarget, ac7::kPrologue_GetFlightParam, sizeof(ac7::kPrologue_GetFlightParam));
    fakeTarget[16] = 0xC3;

    hook::TrampolinePool pool;
    CHECK(pool.Init(2));

    hook::Detour det;
    // Wrong expected byte must fail Prepare cleanly.
    ac7::u8 badExpected[16];
    std::memcpy(badExpected, ac7::kPrologue_GetFlightParam, 16);
    badExpected[0] ^= 0xFF;
    CHECK(!det.Prepare(pool, fakeTarget, reinterpret_cast<void*>(&TestTrampolineWx), badExpected, 16));

    // Exact match: Prepare -> LockReadExec -> Commit -> Uninstall restores original bytes.
    CHECK(det.Prepare(pool, fakeTarget, reinterpret_cast<void*>(&TestTrampolineWx), ac7::kPrologue_GetFlightParam, 16));
    CHECK(pool.LockReadExec());
    CHECK(det.Commit());
    CHECK(det.IsInstalled());
    CHECK(fakeTarget[0] == 0xFF && fakeTarget[1] == 0x25);
    CHECK(fakeTarget[14] == 0x90 && fakeTarget[15] == 0x90);

    det.Uninstall();
    CHECK(!det.IsInstalled());
    CHECK(std::memcmp(fakeTarget, ac7::kPrologue_GetFlightParam, 16) == 0);

    pool.Destroy();
    ::VirtualFree(fakeTarget, 0, MEM_RELEASE);
    std::printf("[PASS] TrampolineWx\n");
}

void TestReferenceImage(const char* path) {
    std::ifstream ifs(path, std::ios::in | std::ios::binary | std::ios::ate);
    CHECK(ifs.is_open());
    if (!ifs.is_open()) {
        return;
    }
    const std::streamoff sz = ifs.tellg();
    CHECK(sz >= static_cast<std::streamoff>(ac7::kExpectedSizeOfImage));
    std::vector<ac7::u8> img(static_cast<std::size_t>(sz));
    ifs.seekg(0, std::ios::beg);
    ifs.read(reinterpret_cast<char*>(img.data()), sz);
    CHECK(ifs.good());

    ac7::u32 stamp = 0;
    ac7::u32 soi = 0;
    CHECK(ac7::ReadPe64ImageInfo(img.data(), img.size(), &stamp, &soi));
    CHECK(ac7::IsExpectedBuildPeInfo(stamp, soi));
    CHECK(ac7::CheckPeIdentity(img.data(), img.size(), &stamp, &soi));
    CHECK(stamp == ac7::kExpectedTimeDateStamp);
    CHECK(soi == ac7::kExpectedSizeOfImage);

    // Exact 16-byte RIP-independent prologue at 0x0081A140.
    CHECK(std::memcmp(
        img.data() + ac7::rva::APlayerPlane_GetFlightParam,
        ac7::kPrologue_GetFlightParam,
        sizeof(ac7::kPrologue_GetFlightParam)) == 0);

    // Verify 1/3.6 km/h -> m/s constant at 0x02703924 matches ac7::kKmhToMs bit-for-bit.
    float exeScale = 0.0f;
    std::memcpy(&exeScale, img.data() + 0x02703924u, sizeof(exeScale));
    CHECK(std::memcmp(&exeScale, &ac7::kKmhToMs, sizeof(float)) == 0);

    std::printf("[PASS] ReferenceImageCheck: GUID, 0x0081A140 (16B) prologue & unit scale (1/3.6) verified.\n");

#ifdef AC7_ENABLE_PORTABLE
    ac7p::PeImageInfo pe;
    CHECK(ac7p::ParsePeImage(img.data(), img.size(), pe));
    CHECK(ac7p::IsNov2022Build(pe, true));
    const upsm::ResolvedTargets res = upsm::ResolvePortableTargets(pe);
    CHECK(res.valid);
    CHECK(res.getFlightParamRva == ac7::rva::APlayerPlane_GetFlightParam);
    CHECK(res.gEngineRva == ac7::rva::g_Engine);
    CHECK(res.flightParamSpeedEndOff == ac7::kFlightParam_PsmSpeedEndMs);
    CHECK(res.flightParamAbilityOff == ac7::kFlightParam_PsmAbility);
    std::size_t dynSteal = 0u;
    CHECK(ac7p::ComputeSafeStealLen(img.data() + res.getFlightParamRva, 32u, 14u, 32u, dynSteal) && dynSteal == 16u);
    std::printf("[PASS] ForcedPortableParityCheck: 100%% match to Nov 2022 RVAs & FlightParam offsets.\n");
#endif
}

} // namespace

int main(int argc, char** argv) {
    int groups = 5;
    TestModeAndSpeedParsing();
    TestComputePsmOutput();
    TestAtomicConfigSnapshot();
    TestPeBuildCheck();
    TestTrampolineWx();
    if (argc > 1 && argv[1] && argv[1][0] != '\0') {
        ++groups;
        TestReferenceImage(argv[1]);
    }
    std::printf("Summary: %d test group(s) completed, %d assertion failure(s).\n", groups, g_Failures);
    return (g_Failures == 0) ? 0 : 1;
}

// Offline unit & reference-image verification suite for UniversalPSM.

#include "../src/ac7_offsets.h"
#include "../src/config.h"
#include "../src/trampoline.h"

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

    // Speed clamping and parsing.
    CHECK(Near(upsm::ClampMaxSpeedKmh(0.0f), 0.0f));
    CHECK(Near(upsm::ClampMaxSpeedKmh(-100.0f), 0.0f));
    CHECK(Near(upsm::ClampMaxSpeedKmh(10.0f), upsm::kMinCustomSpeedKmh));
    CHECK(Near(upsm::ClampMaxSpeedKmh(500.0f), 500.0f));
    CHECK(Near(upsm::ClampMaxSpeedKmh(99999.0f), upsm::kMaxCustomSpeedKmh));
    CHECK(Near(upsm::ClampMaxSpeedKmh(std::numeric_limits<float>::quiet_NaN()), 0.0f));
    CHECK(Near(upsm::ClampMaxSpeedKmh(std::numeric_limits<float>::infinity()), 0.0f));

    CHECK(Near(upsm::ParseSpeedKmh("3000", 0.0f), 3000.0f));
    CHECK(Near(upsm::ParseSpeedKmh("\"750.5\"", 0.0f), 750.5f));
    CHECK(Near(upsm::ParseSpeedKmh("0", 500.0f), 0.0f));
    CHECK(Near(upsm::ParseSpeedKmh("abc", 500.0f), 500.0f));
    CHECK(Near(upsm::ParseSpeedKmh("500kmh", 250.0f), 250.0f));

    // INI parser (BOM, comments, quotes, non-General ignored, invalid mode reported).
    bool bad = false;
    const std::string ini =
        "\xEF\xBB\xBF; header\n"
        "[General]\n"
        "Mode = \"kulbit\" ; enable all\n"
        "MaxSpeedKmh = 1200 # comment\n"
        "VerboseLogging = 0\n"
        "[Other]\n"
        "Mode = disable\n";
    upsm::Config c = upsm::ParseIniText(ini, &bad);
    CHECK(!bad);
    CHECK(c.mode == upsm::PsmMode::Kulbit);
    CHECK(Near(c.maxSpeedKmh, 1200.0f));
    CHECK(!c.verboseLogging);

    upsm::Config cBad = upsm::ParseIniText("[General]\nMode = invalid_val\n", &bad);
    CHECK(bad);
    CHECK(cBad.mode == upsm::PsmMode::Default);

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
    CHECK(r.ability == ac7::kPsm_Cobra && Near(r.speedEndMs, ms500) && r.changed);

    std::printf("[PASS] ComputePsmOutput\n");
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
}

} // namespace

int main(int argc, char** argv) {
    int groups = 3;
    TestModeAndSpeedParsing();
    TestComputePsmOutput();
    TestTrampolineWx();
    if (argc > 1 && argv[1] && argv[1][0] != '\0') {
        ++groups;
        TestReferenceImage(argv[1]);
    }
    std::printf("Summary: %d test group(s) completed, %d assertion failure(s).\n", groups, g_Failures);
    return (g_Failures == 0) ? 0 : 1;
}

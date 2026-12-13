#include "qa/gba_qa_checks.hpp"

#include <array>
#include <cstdio>

namespace {

void runSmokeLoopScenario(gba_qa::QaRunner& qa) {
    using namespace gba_platform;
    using namespace gba_engine;

    GBA_QA_CHECK(qa, GbaPlatform::init("j2me_gba_smoke"));
    GbaDisplay::initPreset(J2meResolutionPreset::Res240x320, ViewportMode::PanCamera);
    GbaInput::init();
    GbaAudio::init();
    GbaSave::init();
    GbaBitmapFont::init(12);

    // Register a small ROM asset table and verify lookup
    static constexpr uint8_t kSampleMap[] = {0x00, 0x02, 0x00, 0x02, 0x00, 0x01, 0x00, 0x02};
    static constexpr RomAssetEntry kAssets[] = {
        {"/data/map0.bin", kSampleMap, sizeof(kSampleMap)}
    };
    GbaPlatform::registerRomAssetTable(kAssets, 1);

    const uint8_t* mapPtr = nullptr;
    size_t mapSize = 0;
    GBA_QA_CHECK(qa, GbaPlatform::findRomAsset("data/map0.bin", mapPtr, mapSize));
    GBA_QA_CHECK(qa, mapSize == sizeof(kSampleMap));

    GbaGraphics gfx;
    int heroX = 120;
    int heroY = 160;

    for (int frame = 0; frame < 60; ++frame) {
        GbaPlatform::beginFrame();
        gfx.beginFrame(GbaDisplay::kScreenWidth, GbaDisplay::kScreenHeight);

        RawGbaButtons pad{};
        if (frame < 15) {
            pad.down = true;
            heroY += 2;
        } else if (frame == 20) {
            pad.l = true;
            pad.right = true; // Select Radial8 slot 2 ('3')
        } else if (frame == 21) {
            pad.l = false; // Confirm '3'
        } else if (frame == 30) {
            pad.a = true; // FIRE
        }
        GbaInput::update(pad);

        GbaDisplay::focusCameraOn(heroX, heroY);
        const ViewportTransform& vp = GbaDisplay::viewport();
        gfx.drawSprite(nullptr, vp.mapX(heroX), vp.mapY(heroY), 16, 16, HCENTER | VCENTER);
        GbaBitmapFont::drawUtf8(gfx, nullptr, "HP: 100/100 - Th\xE1\xBB\xAD nghi\xE1\xBB\x87m", 4, 4, LEFT | TOP, 1);

        gfx.endFrame();
        GbaPlatform::advanceGameTicksMs(16);
        GbaPlatform::endFrame();
    }

    GBA_QA_CHECK(qa, GbaPlatform::frameCount() == 60);
    GBA_QA_CHECK(qa, GbaPlatform::getTicksMs() == 1000ULL);
    GBA_QA_CHECK(qa, gba_qa::checkMemoryBudget(16384, 65536, 1048576));
    GBA_QA_CHECK(qa, gba_qa::checkPpuBudget(gfx.spritesPeak(), 8192, 16384));

    GbaAudio::shutdown();
    GbaPlatform::shutdown();
}

} // namespace

int main() {
    gba_qa::QaRunner qa;

    gba_qa::verifyFloorDivAndFixedMath(qa);
    gba_qa::verifyByteReaderWriter(qa);
    gba_qa::verifyUtf8EdgeCases(qa);
    gba_qa::verifyStaticPoolAndQueue(qa);
    gba_qa::verifyDisplayModesAndCpuBudget(qa);
    gba_qa::verifyInputAndQuickWheel(qa);
    gba_qa::verifySramSaveAndCorruption(qa);
    gba_qa::verifyVietnameseBitmapFont(qa);
    gba_qa::verifyGbaGraphicsAndOamBudget(qa);
    gba_qa::verifyAudioState(qa);
    runSmokeLoopScenario(qa);

    std::printf("GBA Host QA Smoke Results: %d passed, %d failed\n", qa.passed, qa.failed);
    return qa.failed == 0 ? 0 : 1;
}

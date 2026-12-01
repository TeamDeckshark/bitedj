#include "engine/controls/beatpadcontrol.h"

#include <gtest/gtest.h>

#include <memory>

#include "control/controlproxy.h"
#include "engine/controls/loopingcontrol.h"
#include "test/mockedenginebackendtest.h"

using namespace mixxx;

namespace {

constexpr double kOneBeatFrames = 22050; // 120 BPM at 44.1 kHz.
constexpr double kMaxAbsError = 0.000001;

void press(PollingControlProxy* pControl) {
    pControl->set(1.0);
    pControl->set(0.0);
}

} // namespace

TEST(BeatPadLadderTest, StepsThroughTheLadderInOrder) {
    EXPECT_DOUBLE_EQ(1.0 / 8, beatpad::steppedSize(1.0 / 16, 1));
    EXPECT_DOUBLE_EQ(1.0 / 3, beatpad::steppedSize(1.0 / 4, 1));
    EXPECT_DOUBLE_EQ(1.0 / 2, beatpad::steppedSize(1.0 / 3, 1));
    EXPECT_DOUBLE_EQ(1.0 / 4, beatpad::steppedSize(1.0 / 3, -1));
    EXPECT_DOUBLE_EQ(3, beatpad::steppedSize(2, 1));
    EXPECT_DOUBLE_EQ(4, beatpad::steppedSize(3, 1));
    EXPECT_DOUBLE_EQ(3, beatpad::steppedSize(4, -1));
    EXPECT_DOUBLE_EQ(-3, beatpad::steppedSize(-2, 1));
    EXPECT_DOUBLE_EQ(16, beatpad::steppedSize(8, 1));
    EXPECT_DOUBLE_EQ(32, beatpad::steppedSize(16, 1));
    EXPECT_DOUBLE_EQ(16, beatpad::steppedSize(32, -1));
    EXPECT_DOUBLE_EQ(-32, beatpad::steppedSize(-16, 1));
}

TEST(BeatPadLadderTest, StopsAtBothEnds) {
    EXPECT_DOUBLE_EQ(32, beatpad::steppedSize(32, 1));
    EXPECT_DOUBLE_EQ(1.0 / 16, beatpad::steppedSize(1.0 / 16, -1));
}

TEST(BeatPadLadderTest, KeepsTheSignOfAJump) {
    EXPECT_DOUBLE_EQ(-2, beatpad::steppedSize(-1, 1));
    EXPECT_DOUBLE_EQ(-1.0 / 2, beatpad::steppedSize(-1, -1));
}

TEST(BeatPadLadderTest, AnOffLadderSizeStepsOntoTheLadder) {
    // A controller's x16 bank (128, 64) sits above the ladder: down comes
    // back onto it, up has nowhere to go.
    EXPECT_DOUBLE_EQ(32, beatpad::steppedSize(64, -1));
    EXPECT_DOUBLE_EQ(64, beatpad::steppedSize(64, 1));
    EXPECT_DOUBLE_EQ(-32, beatpad::steppedSize(-128, -1));
    EXPECT_DOUBLE_EQ(1, beatpad::steppedSize(0.75, 1));
    EXPECT_DOUBLE_EQ(0.5, beatpad::steppedSize(0.75, -1));
    // 1/3 read back from mixxx.cfg with a rounding error is still 1/3.
    EXPECT_DOUBLE_EQ(1.0 / 2, beatpad::steppedSize(0.33333333333333, 1));
}

TEST(BeatPadLadderTest, DefaultsAreTheShippedMappings) {
    const double loops[] = {0.25, 0.5, 1, 2, 4, 8, 16, 32};
    const double jumps[] = {-1, 1, -2, 2, -4, 4, -8, 8};
    for (int pad = 1; pad <= beatpad::kPadCount; ++pad) {
        EXPECT_DOUBLE_EQ(loops[pad - 1], beatpad::defaultSize(beatpad::Kind::Loop, pad));
        EXPECT_DOUBLE_EQ(jumps[pad - 1], beatpad::defaultSize(beatpad::Kind::Jump, pad));
    }
}

TEST(BeatPadLadderTest, FormatsAsBeats) {
    EXPECT_EQ(QStringLiteral("1/16"), beatpad::formatSize(1.0 / 16));
    EXPECT_EQ(QStringLiteral("1/3"), beatpad::formatSize(1.0 / 3));
    EXPECT_EQ(QStringLiteral("1"), beatpad::formatSize(1));
    EXPECT_EQ(QStringLiteral("32"), beatpad::formatSize(32));
    EXPECT_EQ(QStringLiteral("8"), beatpad::formatSize(-8));
    EXPECT_EQ(QStringLiteral("1.5"), beatpad::formatSize(1.5));
}

TEST(BeatPadLadderTest, OnlyDecksHavePads) {
    EXPECT_TRUE(beatpad::hasPads(QStringLiteral("[Channel1]")));
    EXPECT_TRUE(beatpad::hasPads(QStringLiteral("[Channel4]")));
    EXPECT_FALSE(beatpad::hasPads(QStringLiteral("[Sampler1]")));
    EXPECT_FALSE(beatpad::hasPads(QStringLiteral("[PreviewDeck1]")));
}

class BeatPadSizeControlTest : public MixxxTest {};

TEST_F(BeatPadSizeControlTest, AStepIsSavedAndReadBack) {
    const QString group = QStringLiteral("[Channel9]");
    const ConfigKey cfgKey = beatpad::configKey(group, beatpad::Kind::Loop, 4);
    EXPECT_EQ(QStringLiteral("[BiteDJ]"), cfgKey.group);
    {
        BeatPadSizeControl size(group, beatpad::Kind::Loop, 4, config());
        EXPECT_DOUBLE_EQ(2, size.size());
        // Untouched pads write nothing: the default can still change.
        EXPECT_FALSE(config()->exists(cfgKey));
        PollingControlProxy down(group, QStringLiteral("beatloop_pad4_size_down"));
        // 2 -> 1 -> 1/2 -> 1/3
        press(&down);
        press(&down);
        press(&down);
        EXPECT_DOUBLE_EQ(1.0 / 3, size.size());
        EXPECT_TRUE(config()->exists(cfgKey));
    }
    BeatPadSizeControl restored(group, beatpad::Kind::Loop, 4, config());
    EXPECT_DOUBLE_EQ(1.0 / 3, restored.size());
    restored.resetToDefault();
    EXPECT_DOUBLE_EQ(2, restored.size());
    EXPECT_FALSE(config()->exists(cfgKey));
}

TEST_F(BeatPadSizeControlTest, AWriteOutsideTheEngineRangeIsRefused) {
    const QString group = QStringLiteral("[Channel9]");
    BeatPadSizeControl loop(group, beatpad::Kind::Loop, 1, config());
    BeatPadSizeControl jump(group, beatpad::Kind::Jump, 1, config());
    PollingControlProxy loopSize(group, QStringLiteral("beatloop_pad1_size"));
    PollingControlProxy jumpSize(group, QStringLiteral("beatjump_pad1_size"));
    loopSize.set(-4); // no negative loops
    loopSize.set(1024);
    EXPECT_DOUBLE_EQ(0.25, loop.size());
    jumpSize.set(0);
    EXPECT_DOUBLE_EQ(-1, jump.size());
    // A controller's x16 bank is off the ladder but in range.
    jumpSize.set(-16);
    EXPECT_DOUBLE_EQ(-16, jump.size());
    loopSize.set(128);
    EXPECT_DOUBLE_EQ(128, loop.size());
}

TEST_F(BeatPadSizeControlTest, AGarbledSavedSizeFallsBackToTheDefault) {
    const QString group = QStringLiteral("[Channel9]");
    config()->setValue(beatpad::configKey(group, beatpad::Kind::Loop, 2), QStringLiteral("abc"));
    config()->setValue(beatpad::configKey(group, beatpad::Kind::Loop, 3), QStringLiteral("-1"));
    BeatPadSizeControl two(group, beatpad::Kind::Loop, 2, config());
    BeatPadSizeControl three(group, beatpad::Kind::Loop, 3, config());
    EXPECT_DOUBLE_EQ(0.5, two.size());
    EXPECT_DOUBLE_EQ(1, three.size());
}

class BeatPadEngineTest : public MockedEngineBackendTest {
  protected:
    void SetUp() override {
        MockedEngineBackendTest::SetUp();
        m_pTrack1->trySetBpm(120.0);
        m_pLoopEnabled = std::make_unique<PollingControlProxy>(m_sGroup1, "loop_enabled");
        m_pLoopStart = std::make_unique<PollingControlProxy>(m_sGroup1, "loop_start_position");
        m_pLoopEnd = std::make_unique<PollingControlProxy>(m_sGroup1, "loop_end_position");
        m_pSlip = std::make_unique<PollingControlProxy>(m_sGroup1, "slip_enabled");
        ProcessBuffer();
    }

    std::unique_ptr<PollingControlProxy> control(const QString& item) {
        return std::make_unique<PollingControlProxy>(m_sGroup1, item);
    }

    double loopLengthFrames() const {
        return mixxx::audio::FramePos::fromEngineSamplePos(m_pLoopEnd->get()) -
                mixxx::audio::FramePos::fromEngineSamplePos(m_pLoopStart->get());
    }

    mixxx::audio::FramePos currentFramePos() {
        return m_pChannel1->getEngineBuffer()->m_pLoopingControl->frameInfo().currentPosition;
    }

    std::unique_ptr<PollingControlProxy> m_pLoopEnabled;
    std::unique_ptr<PollingControlProxy> m_pLoopStart;
    std::unique_ptr<PollingControlProxy> m_pLoopEnd;
    std::unique_ptr<PollingControlProxy> m_pSlip;
};

TEST_F(BeatPadEngineTest, ALoopPadLoopsItsOwnSize) {
    auto pToggle = control(QStringLiteral("beatloop_pad5_toggle"));
    auto pEnabled = control(QStringLiteral("beatloop_pad5_enabled"));
    press(pToggle.get());
    EXPECT_TRUE(m_pLoopEnabled->toBool());
    EXPECT_TRUE(pEnabled->toBool());
    EXPECT_NEAR(4 * kOneBeatFrames, loopLengthFrames(), kMaxAbsError);
    // The pad toggles its loop back off.
    press(pToggle.get());
    EXPECT_FALSE(m_pLoopEnabled->toBool());
    EXPECT_FALSE(pEnabled->toBool());
}

TEST_F(BeatPadEngineTest, ARetunedPadLoopsTheNewSizeEvenWithNoBeatloopControlForIt) {
    auto pSize = control(QStringLiteral("beatloop_pad1_size"));
    auto pUp = control(QStringLiteral("beatloop_pad1_size_up"));
    auto pEnabled = control(QStringLiteral("beatloop_pad1_enabled"));
    press(pUp.get());
    EXPECT_DOUBLE_EQ(1.0 / 3, pSize->get());
    press(control(QStringLiteral("beatloop_pad1_toggle")).get());
    EXPECT_TRUE(m_pLoopEnabled->toBool());
    EXPECT_TRUE(pEnabled->toBool());
    EXPECT_NEAR(kOneBeatFrames / 3, loopLengthFrames(), 1);
}

TEST_F(BeatPadEngineTest, PadsLightForARunningLoopOfTheirSizeOnly) {
    auto pPad3 = control(QStringLiteral("beatloop_pad3_enabled"));
    auto pPad4 = control(QStringLiteral("beatloop_pad4_enabled"));
    // A loop of 2 beats from anywhere lights the pad holding 2.
    press(control(QStringLiteral("beatloop_2_activate")).get());
    EXPECT_FALSE(pPad3->toBool());
    EXPECT_TRUE(pPad4->toBool());
    // Retuning the lit pad away from the running size unlights it.
    press(control(QStringLiteral("beatloop_pad4_size_up")).get());
    EXPECT_FALSE(pPad4->toBool());
    // A manual loop is nobody's pad.
    press(control(QStringLiteral("reloop_toggle")).get());
    EXPECT_FALSE(m_pLoopEnabled->toBool());
    m_pLoopStart->set(0);
    m_pLoopEnd->set(1000);
    press(control(QStringLiteral("reloop_toggle")).get());
    EXPECT_TRUE(m_pLoopEnabled->toBool());
    EXPECT_FALSE(pPad3->toBool());
    EXPECT_FALSE(pPad4->toBool());
}

TEST_F(BeatPadEngineTest, ARollRetunedWhileHeldStillLetsGo) {
    auto pRoll = control(QStringLiteral("beatlooproll_pad2_activate"));
    auto pUp = control(QStringLiteral("beatloop_pad2_size_up"));
    pRoll->set(1.0);
    EXPECT_TRUE(m_pLoopEnabled->toBool());
    EXPECT_TRUE(m_pSlip->toBool());
    press(pUp.get());
    pRoll->set(0.0);
    EXPECT_FALSE(m_pLoopEnabled->toBool());
    EXPECT_FALSE(m_pSlip->toBool());
    // The next roll is the new size.
    pRoll->set(1.0);
    EXPECT_NEAR(kOneBeatFrames, loopLengthFrames(), kMaxAbsError);
    pRoll->set(0.0);
    EXPECT_FALSE(m_pSlip->toBool());
}

TEST_F(BeatPadEngineTest, AJumpPadJumpsItsSignedSize) {
    auto pJumpSize = control(QStringLiteral("beatjump_size"));
    press(control(QStringLiteral("beatjump_pad4_activate")).get());
    ProcessBuffer();
    EXPECT_NEAR(2 * kOneBeatFrames, currentFramePos().value(), kMaxAbsError);
    EXPECT_DOUBLE_EQ(2, pJumpSize->get());
    press(control(QStringLiteral("beatjump_pad1_activate")).get());
    ProcessBuffer();
    EXPECT_NEAR(kOneBeatFrames, currentFramePos().value(), kMaxAbsError);
    EXPECT_DOUBLE_EQ(1, pJumpSize->get());
}

TEST_F(BeatPadEngineTest, ResetPutsBackTheDefaults) {
    auto pSize = control(QStringLiteral("beatjump_pad6_size"));
    press(control(QStringLiteral("beatjump_pad6_size_down")).get());
    EXPECT_DOUBLE_EQ(3, pSize->get());
    EXPECT_TRUE(config()->exists(
            beatpad::configKey(m_sGroup1, beatpad::Kind::Jump, 6)));
    press(control(QStringLiteral("beatjump_pads_reset")).get());
    EXPECT_DOUBLE_EQ(4, pSize->get());
    EXPECT_FALSE(config()->exists(
            beatpad::configKey(m_sGroup1, beatpad::Kind::Jump, 6)));
}

TEST_F(BeatPadEngineTest, CustomizedFlagsFollowTheirOwnKindOfPad) {
    auto pLoopCustomized = control(QStringLiteral("beatloop_pads_customized"));
    auto pJumpCustomized = control(QStringLiteral("beatjump_pads_customized"));
    EXPECT_FALSE(pLoopCustomized->toBool());
    EXPECT_FALSE(pJumpCustomized->toBool());
    // Retuning a jump pad flags the jump pads only.
    press(control(QStringLiteral("beatjump_pad3_size_up")).get());
    EXPECT_FALSE(pLoopCustomized->toBool());
    EXPECT_TRUE(pJumpCustomized->toBool());
    // Stepping back onto the default clears it without a reset.
    press(control(QStringLiteral("beatjump_pad3_size_down")).get());
    EXPECT_FALSE(pJumpCustomized->toBool());
    press(control(QStringLiteral("beatloop_pad7_size_down")).get());
    EXPECT_TRUE(pLoopCustomized->toBool());
    EXPECT_FALSE(pJumpCustomized->toBool());
    press(control(QStringLiteral("beatloop_pads_reset")).get());
    EXPECT_FALSE(pLoopCustomized->toBool());
}

TEST_F(BeatPadEngineTest, ThePreviewDeckHasNoPads) {
    EXPECT_FALSE(ControlObject::exists(
            ConfigKey(m_sPreviewGroup, QStringLiteral("beatloop_pad1_size"))));
    EXPECT_TRUE(ControlObject::exists(ConfigKey(m_sGroup1, QStringLiteral("beatloop_pad1_size"))));
}

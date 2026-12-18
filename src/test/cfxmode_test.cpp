#include "effects/cfxmode.h"

#include <gtest/gtest.h>

namespace {

// Out-of-range values (a hand-edited effects.xml) fall back to Filter, which
// is what the knobs did before the mode existed.
TEST(CfxModeTest, ParameterValueMapsToMode) {
    EXPECT_EQ(CfxMode::Filter, CfxCurve::modeFromParameterValue(0.0));
    EXPECT_EQ(CfxMode::Crush, CfxCurve::modeFromParameterValue(1.0));
    EXPECT_EQ(CfxMode::Sweep, CfxCurve::modeFromParameterValue(2.0));
    EXPECT_EQ(CfxMode::Filter, CfxCurve::modeFromParameterValue(3.0));
    EXPECT_EQ(CfxMode::Filter, CfxCurve::modeFromParameterValue(-1.0));
    EXPECT_EQ(CfxMode::Filter,
            CfxCurve::modeFromParameterValue(CfxCurve::kModeDefault));
}

// At the detent, and in the dead zone just off it, Crush is clean: full bit
// depth and every frame sampled.
TEST(CfxModeTest, CrushIsCleanAtTheDetent) {
    EXPECT_DOUBLE_EQ(0.0, CfxCurve::crushAmount(0.0));
    EXPECT_DOUBLE_EQ(0.0, CfxCurve::crushAmount(CfxCurve::kCrushDeadZone));
    EXPECT_DOUBLE_EQ(CfxCurve::kCrushMaxBits, CfxCurve::crushBitDepth(0.0));
    EXPECT_DOUBLE_EQ(1.0, CfxCurve::crushRate(0.0));
}

TEST(CfxModeTest, CrushIsHardestAtTheStop) {
    EXPECT_DOUBLE_EQ(1.0, CfxCurve::crushAmount(1.0));
    EXPECT_DOUBLE_EQ(CfxCurve::kCrushMinBits, CfxCurve::crushBitDepth(1.0));
    EXPECT_NEAR(CfxCurve::kCrushMinRate, CfxCurve::crushRate(1.0), 1e-12);
}

// Turning further never makes Crush cleaner.
TEST(CfxModeTest, CrushIsMonotonic) {
    double previousBits = CfxCurve::crushBitDepth(CfxCurve::crushAmount(0.0));
    double previousRate = CfxCurve::crushRate(CfxCurve::crushAmount(0.0));
    for (int step = 1; step <= 100; ++step) {
        const double amount = CfxCurve::crushAmount(step / 100.0);
        const double bits = CfxCurve::crushBitDepth(amount);
        const double rate = CfxCurve::crushRate(amount);
        EXPECT_LE(bits, previousBits) << "at travel=" << step / 100.0;
        EXPECT_LE(rate, previousRate) << "at travel=" << step / 100.0;
        previousBits = bits;
        previousRate = rate;
    }
}

// At the detent Sweep runs neither filter, so the deck sounds as it does in
// Filter mode with the knob centred.
TEST(CfxModeTest, SweepIsBypassedAtTheDetent) {
    const CfxCurve::Band band = CfxCurve::sweepBand(0.0, 0.0);
    EXPECT_DOUBLE_EQ(CfxCurve::kBypassLowCorner, band.lowPassHz);
    EXPECT_DOUBLE_EQ(CfxCurve::kBypassHighCorner, band.highPassHz);
}

// At either stop both filters run, as a band the stated width around a
// centre moved the stated range down (left) or up (right).
TEST(CfxModeTest, SweepIsANarrowBandAtTheStops) {
    for (const bool right : {false, true}) {
        const CfxCurve::Band band = right ? CfxCurve::sweepBand(0.0, 1.0)
                                          : CfxCurve::sweepBand(1.0, 0.0);
        EXPECT_LT(band.lowPassHz, CfxCurve::kBypassLowCorner);
        EXPECT_GT(band.highPassHz, CfxCurve::kBypassHighCorner);
        EXPECT_NEAR(CfxCurve::kSweepNarrowOctaves,
                std::log2(band.lowPassHz / band.highPassHz),
                1e-9);
        const double centre = std::sqrt(band.lowPassHz * band.highPassHz);
        const double expected = right
                ? CfxCurve::kSweepCentreHz * CfxCurve::kSweepCentreRange
                : CfxCurve::kSweepCentreHz / CfxCurve::kSweepCentreRange;
        EXPECT_NEAR(expected, centre, 1e-6);
    }
}

// The band's centre moves one way with travel: down to the left, up to the
// right, and its corners never cross.
TEST(CfxModeTest, SweepCentreMovesWithTheKnob) {
    double previousLeft = CfxCurve::kSweepCentreHz;
    double previousRight = CfxCurve::kSweepCentreHz;
    for (int step = 1; step <= 100; ++step) {
        const double travel = step / 100.0;
        const CfxCurve::Band left = CfxCurve::sweepBand(travel, 0.0);
        const CfxCurve::Band right = CfxCurve::sweepBand(0.0, travel);
        EXPECT_GT(left.lowPassHz, left.highPassHz) << "at travel=" << travel;
        EXPECT_GT(right.lowPassHz, right.highPassHz) << "at travel=" << travel;
        if (left.lowPassHz < CfxCurve::kBypassLowCorner &&
                left.highPassHz > CfxCurve::kBypassHighCorner) {
            const double centre = std::sqrt(left.lowPassHz * left.highPassHz);
            EXPECT_LT(centre, previousLeft) << "at travel=" << travel;
            previousLeft = centre;
        }
        if (right.lowPassHz < CfxCurve::kBypassLowCorner &&
                right.highPassHz > CfxCurve::kBypassHighCorner) {
            const double centre = std::sqrt(right.lowPassHz * right.highPassHz);
            EXPECT_GT(centre, previousRight) << "at travel=" << travel;
            previousRight = centre;
        }
    }
}

} // namespace

#pragma once

#include <algorithm>
#include <cmath>

/// What a deck's CFX knob (the FILTER knob on the DDJ-400 / FLX4, super1 of
/// [QuickEffectRack1_[ChannelN]]) does. A parameter of the CFX Filter effect,
/// every deck's default QuickEffect, so each deck has its own:
/// [QuickEffectRack1_[ChannelN]_Effect1],button_parameter1. Not saved: Mixxx
/// stores a deck's QuickEffect by preset name only, so like keylock and
/// quantize every deck starts each launch on Filter.
///
/// The knob mapping does not change between modes: the effect keeps its lpf /
/// hpf parameters, linked left and right of the centre detent, and reads them
/// as how far the knob is turned each way.
enum class CfxMode {
    /// Low-pass to the left, high-pass to the right.
    Filter = 0,
    /// The same filter, with the signal bit-crushed and downsampled harder
    /// the further the knob is turned either way.
    Crush = 1,
    /// A resonant band-pass that narrows as the knob is turned and sweeps its
    /// centre down to the left and up to the right.
    Sweep = 2,
};

namespace CfxCurve {

/// The effect's "mode" parameter: 0 = Filter, 1 = Crush, 2 = Sweep.
constexpr int kModeCount = 3;

/// Filter is what the knob has always done.
constexpr double kModeDefault = static_cast<double>(CfxMode::Filter);

inline CfxMode modeFromParameterValue(double value) {
    const int index = static_cast<int>(std::lround(value));
    if (index < 0 || index >= kModeCount) {
        return CfxMode::Filter;
    }
    return static_cast<CfxMode>(index);
}

/// Corner frequencies at which the effect's low-pass and high-pass are
/// bypassed rather than run.
constexpr double kBypassLowCorner = 22050.0;
constexpr double kBypassHighCorner = 13.0;

/// Knob travel either side of the detent below which Crush leaves the signal
/// alone, so a knob resting a hair off centre does not grit the deck.
constexpr double kCrushDeadZone = 1.0 / 64.0;
/// Bit depth and sample-and-hold rate (fraction of the engine rate) at the
/// stops. 4 bits at a tenth of the rate is well into lo-fi, still musical.
constexpr double kCrushMinBits = 4.0;
constexpr double kCrushMaxBits = 16.0;
constexpr double kCrushMinRate = 0.1;

/// How hard Crush works, 0.0 (clean) to 1.0 (at a stop), from knob travel.
inline double crushAmount(double travel) {
    travel = std::clamp(travel, 0.0, 1.0);
    if (travel <= kCrushDeadZone) {
        return 0.0;
    }
    return (travel - kCrushDeadZone) / (1.0 - kCrushDeadZone);
}

inline double crushBitDepth(double amount) {
    amount = std::clamp(amount, 0.0, 1.0);
    return kCrushMaxBits - (kCrushMaxBits - kCrushMinBits) * amount;
}

/// Fraction of engine frames that take a new sample; the rest hold the last
/// one. Exponential, so the audible part of the range is spread over the
/// travel instead of bunched at the stop.
inline double crushRate(double amount) {
    amount = std::clamp(amount, 0.0, 1.0);
    return std::pow(kCrushMinRate, amount);
}

/// Sweep's band: centre and width at the detent and at the stops.
constexpr double kSweepCentreHz = 1000.0;
/// The centre moves this many times lower (left) or higher (right) at a stop:
/// 125 Hz to 8 kHz.
constexpr double kSweepCentreRange = 8.0;
/// Wide enough at the detent that both corners land in bypass.
constexpr double kSweepOpenOctaves = 14.0;
constexpr double kSweepNarrowOctaves = 1.5;
/// A low-pass corner above this is bypassed instead of run: a resonant
/// biquad this close to Nyquist would ring instead of opening up.
constexpr double kSweepLowPassBypass = 16000.0;

struct Band {
    double lowPassHz;
    double highPassHz;
};

/// Sweep's corners for the knob turned `left` or `right` of the detent (each
/// 0.0 to 1.0, at most one of them non-zero). A corner that has opened past
/// its bypass point is reported as kBypassLowCorner / kBypassHighCorner.
inline Band sweepBand(double left, double right) {
    left = std::clamp(left, 0.0, 1.0);
    right = std::clamp(right, 0.0, 1.0);
    const double travel = std::max(left, right);
    const double direction = right > left ? 1.0 : -1.0;
    const double centre = kSweepCentreHz *
            std::pow(kSweepCentreRange, direction * travel);
    // sqrt: the band closes quickly off the detent, so the first part of the
    // travel is already a sweep rather than a slow fade into one.
    const double octaves = kSweepOpenOctaves -
            (kSweepOpenOctaves - kSweepNarrowOctaves) * std::sqrt(travel);
    const double halfWidth = std::pow(2.0, octaves / 2.0);

    Band band{centre * halfWidth, centre / halfWidth};
    if (band.lowPassHz >= kSweepLowPassBypass) {
        band.lowPassHz = kBypassLowCorner;
    }
    if (band.highPassHz <= kBypassHighCorner) {
        band.highPassHz = kBypassHighCorner;
    }
    return band;
}

} // namespace CfxCurve

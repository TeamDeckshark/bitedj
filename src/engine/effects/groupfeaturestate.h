#pragma once

#include <optional>

struct GroupFeatureBeatLength {
    // Beat length adjusted by the rate slider
    double seconds;
    // Rate change by temporary actions like scratching
    // and not the rate slider.
    double scratch_rate;
};

/// Bite DJ: the gain the effects manager applied to the buffer just before
/// the effects run, ramped from `previous` at the first frame to `current`
/// at the last. For a deck's postfader effects it is the channel fader times
/// the crossfader, so an effect can tell the music from the fader's level.
struct GroupFeatureFaderGain {
    float previous;
    float current;
};

/// GroupFeatureState communicates metadata about EngineChannels to EffectProcessors.
struct GroupFeatureState {
    GroupFeatureState() = default;

    std::optional<GroupFeatureBeatLength> beat_length;

    // Beat fraction (0.0 to 1.0) of the position at the buffer end.
    // Previous beat is in the current or earlier buffer. The next beat
    // in the next or later buffer.
    std::optional<double> beat_fraction_buffer_end;

    std::optional<double> gain;

    // Set by EngineEffectsManager for every chain it runs.
    std::optional<GroupFeatureFaderGain> fader_gain;
};

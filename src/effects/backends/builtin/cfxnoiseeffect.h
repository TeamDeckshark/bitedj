#pragma once

#include <cstdint>

#include "effects/backends/effectprocessor.h"
#include "util/class.h"
#include "util/types.h"

struct CFXNoiseGroupState : public EffectState {
    explicit CFXNoiseGroupState(const mixxx::EngineParameters& engineParameters)
            : EffectState(engineParameters),
              m_previousLevel(0.0f),
              m_seed(0x9e3779b9u) {
    }

    // The noise level at the end of the last buffer, ramped from.
    CSAMPLE_GAIN m_previousLevel;
    // xorshift32 state.
    std::uint32_t m_seed;
};

/// Bite DJ: white noise added on top of the deck, for Smart CFX's Noise
/// Chopper. Unlike White Noise, which crossfades from the music to
/// full-scale noise, the music is never turned down and the noise is capped
/// well below it (kMaxLevel). The noise also follows the fader the effect
/// runs after (GroupFeatureState::fader_gain), so a closed channel fader or
/// crossfader silences it, as it does the music.
class CFXNoiseEffect : public EffectProcessorImpl<CFXNoiseGroupState> {
  public:
    CFXNoiseEffect() = default;
    ~CFXNoiseEffect() override = default;

    /// Peak level of the noise at amount 1 and the fader fully up: -15 dBFS.
    static constexpr CSAMPLE_GAIN kMaxLevel = 0.178f;

    static QString getId();
    static EffectManifestPointer getManifest();

    void loadEngineEffectParameters(
            const QMap<QString, EngineEffectParameterPointer>& parameters) override;

    void processChannel(
            CFXNoiseGroupState* pState,
            const CSAMPLE* pInput,
            CSAMPLE* pOutput,
            const mixxx::EngineParameters& engineParameters,
            EffectEnableState enableState,
            const GroupFeatureState& groupFeatures) override;

  private:
    QString debugString() const {
        return getId();
    }

    EngineEffectParameterPointer m_pAmount;

    DISALLOW_COPY_AND_ASSIGN(CFXNoiseEffect);
};

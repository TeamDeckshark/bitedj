// CFX Noise, Smart CFX's noise: added on top of the music, capped below it,
// and following the fader it runs after.
#include "effects/backends/builtin/cfxnoiseeffect.h"

#include <gtest/gtest.h>

#include <QMap>
#include <cmath>
#include <vector>

#include "effects/backends/effectmanifest.h"
#include "engine/effects/engineeffectparameter.h"
#include "engine/effects/groupfeaturestate.h"
#include "engine/engine.h"
#include "test/mixxxtest.h"

namespace {

constexpr auto kSampleRate = mixxx::audio::SampleRate(44100);
constexpr SINT kFramesPerBuffer = 1024;

class CfxNoiseEffectTest : public MixxxTest {
  protected:
    CfxNoiseEffectTest()
            : m_engineParameters(kSampleRate, kFramesPerBuffer) {
        const EffectManifestPointer pManifest = CFXNoiseEffect::getManifest();
        for (const auto& pParameter : pManifest->parameters()) {
            m_parameters.insert(pParameter->id(),
                    EngineEffectParameterPointer(new EngineEffectParameter(pParameter)));
        }
        m_effect.loadEngineEffectParameters(m_parameters);
    }

    // The output for `input` (every sample) after a few buffers at `amount`
    // with the fader at `faderGain`: the last buffer, past the level ramp.
    std::vector<CSAMPLE> render(double amount, float faderGain, CSAMPLE input = 0.0f) {
        m_parameters.value("amount")->setValue(amount);
        CFXNoiseGroupState state(m_engineParameters);
        GroupFeatureState features;
        features.fader_gain = GroupFeatureFaderGain{faderGain, faderGain};
        std::vector<CSAMPLE> in(m_engineParameters.samplesPerBuffer(), input);
        std::vector<CSAMPLE> out(in.size());
        for (int buffer = 0; buffer < 3; ++buffer) {
            m_effect.processChannel(&state,
                    in.data(),
                    out.data(),
                    m_engineParameters,
                    EffectEnableState::Enabled,
                    features);
        }
        return out;
    }

    static CSAMPLE peak(const std::vector<CSAMPLE>& buffer, CSAMPLE minus = 0.0f) {
        CSAMPLE result = 0.0f;
        for (const CSAMPLE sample : buffer) {
            result = std::max(result, std::abs(sample - minus));
        }
        return result;
    }

    mixxx::EngineParameters m_engineParameters;
    QMap<QString, EngineEffectParameterPointer> m_parameters;
    CFXNoiseEffect m_effect;
};

TEST_F(CfxNoiseEffectTest, TheKnobsCentreAddsNothing) {
    const std::vector<CSAMPLE> output = render(0.0, 1.0f, 0.25f);
    for (const CSAMPLE sample : output) {
        ASSERT_EQ(0.25f, sample);
    }
}

// At a stop the noise is there, on top of the music, and below kMaxLevel.
TEST_F(CfxNoiseEffectTest, NoiseIsAddedBelowTheMusic) {
    const std::vector<CSAMPLE> output = render(1.0, 1.0f, 0.25f);
    const CSAMPLE noise = peak(output, 0.25f);
    EXPECT_GT(noise, 0.5f * CFXNoiseEffect::kMaxLevel);
    EXPECT_LE(noise, CFXNoiseEffect::kMaxLevel);
}

TEST_F(CfxNoiseEffectTest, NoiseFollowsTheFader) {
    EXPECT_EQ(0.0f, peak(render(1.0, 0.0f)));
    const CSAMPLE quarter = peak(render(1.0, 0.25f));
    EXPECT_GT(quarter, 0.0f);
    EXPECT_LE(quarter, 0.25f * CFXNoiseEffect::kMaxLevel);
}

} // namespace

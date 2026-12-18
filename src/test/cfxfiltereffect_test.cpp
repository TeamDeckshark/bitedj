#include "effects/backends/builtin/cfxfiltereffect.h"

#include <gtest/gtest.h>

#include <QMap>
#include <cmath>
#include <vector>

#include "effects/backends/effectmanifest.h"
#include "effects/cfxmode.h"
#include "engine/effects/engineeffectparameter.h"
#include "engine/effects/groupfeaturestate.h"
#include "engine/engine.h"
#include "test/mixxxtest.h"
#include "util/math.h"

namespace {

constexpr auto kSampleRate = mixxx::audio::SampleRate(44100);
constexpr SINT kFramesPerBuffer = 1024;

// The CFX Filter effect run directly, the way the engine runs a deck's
// QuickEffect.
class CfxFilterEffectTest : public MixxxTest {
  protected:
    CfxFilterEffectTest()
            : m_engineParameters(kSampleRate, kFramesPerBuffer) {
        const EffectManifestPointer pManifest = CFXFilterEffect::getManifest();
        for (const auto& pParameter : pManifest->parameters()) {
            m_parameters.insert(pParameter->id(),
                    EngineEffectParameterPointer(new EngineEffectParameter(pParameter)));
        }
        m_effect = std::make_unique<CFXFilterEffect>();
        m_effect->loadEngineEffectParameters(m_parameters);
    }

    // `knob` as the FILTER knob's position, 0.0 (left stop) to 1.0 (right),
    // split into the lpf / hpf positions the effect's metaknob links give it.
    void setKnob(double knob) {
        m_parameters.value("lpf")->setValue(math_min(1.0, 2.0 * knob));
        m_parameters.value("hpf")->setValue(math_max(0.0, 2.0 * knob - 1.0));
    }

    // Runs `buffers` buffers of a stereo sine at `hz` through a fresh deck
    // state and returns the last one, by then past the filters' settling.
    std::vector<CSAMPLE> render(CfxMode mode, double knob, double hz, int buffers = 12) {
        m_parameters.value("mode")->setValue(static_cast<double>(mode));
        setKnob(knob);
        CFXFilterGroupState state(m_engineParameters);
        const SINT samples = m_engineParameters.samplesPerBuffer();
        std::vector<CSAMPLE> input(samples);
        std::vector<CSAMPLE> output(samples);
        SINT frame = 0;
        for (int buffer = 0; buffer < buffers; ++buffer) {
            for (SINT i = 0; i < samples; i += 2, ++frame) {
                const auto sample = static_cast<CSAMPLE>(0.5 *
                        std::sin(2.0 * M_PI * hz * frame / kSampleRate.value()));
                input[i] = sample;
                input[i + 1] = sample;
            }
            m_effect->processChannel(&state,
                    input.data(),
                    output.data(),
                    m_engineParameters,
                    EffectEnableState::Enabled,
                    GroupFeatureState());
        }
        m_lastInput = input;
        return output;
    }

    static double rms(const std::vector<CSAMPLE>& buffer) {
        double sum = 0.0;
        for (const CSAMPLE sample : buffer) {
            sum += static_cast<double>(sample) * sample;
        }
        return std::sqrt(sum / buffer.size());
    }

    mixxx::EngineParameters m_engineParameters;
    QMap<QString, EngineEffectParameterPointer> m_parameters;
    std::unique_ptr<CFXFilterEffect> m_effect;
    std::vector<CSAMPLE> m_lastInput;
};

// With the knob at its detent the deck is untouched whatever the mode, so a
// mode change never colours a deck nobody is using the knob on.
// The mode is the effect's own button parameter, so each deck's QuickEffect
// has its own: button_parameter1, defaulting to Filter.
TEST_F(CfxFilterEffectTest, ModeIsAButtonParameterDefaultingToFilter) {
    const EffectManifestPointer pManifest = CFXFilterEffect::getManifest();
    int buttons = 0;
    for (const auto& pParameter : pManifest->parameters()) {
        if (pParameter->parameterType() != EffectParameterType::Button) {
            continue;
        }
        ++buttons;
        EXPECT_EQ(QStringLiteral("mode"), pParameter->id());
        EXPECT_DOUBLE_EQ(CfxCurve::kModeDefault, pParameter->getDefault());
        EXPECT_EQ(CfxCurve::kModeCount, pParameter->getSteps().size());
    }
    EXPECT_EQ(1, buttons);
}

TEST_F(CfxFilterEffectTest, DetentIsTransparentInEveryMode) {
    for (const CfxMode mode : {CfxMode::Filter, CfxMode::Crush, CfxMode::Sweep}) {
        const std::vector<CSAMPLE> output = render(mode, 0.5, 440.0);
        for (size_t i = 0; i < output.size(); ++i) {
            ASSERT_FLOAT_EQ(m_lastInput[i], output[i])
                    << "mode " << static_cast<int>(mode) << " sample " << i;
        }
    }
}

// Just off the detent to the left, where the low-pass is still bypassed, the
// output is Crush alone: samples sit on its bit depth's steps and some frames
// repeat the one before (sample-and-hold), neither of which a sine does.
TEST_F(CfxFilterEffectTest, CrushQuantizesAndHolds) {
    const double travel = 0.06;
    const double amount = CfxCurve::crushAmount(travel);
    const double scale = std::pow(2.0, CfxCurve::crushBitDepth(amount) - 1.0);
    ASSERT_LT(CfxCurve::crushRate(amount), 1.0);

    for (const CfxMode mode : {CfxMode::Crush, CfxMode::Filter}) {
        const std::vector<CSAMPLE> output =
                render(mode, 0.5 - travel / 2.0, 440.0);
        int offStep = 0;
        int held = 0;
        for (size_t i = 0; i < output.size(); i += 2) {
            const double scaled = output[i] * scale;
            if (std::abs(std::round(scaled) - scaled) > 1e-2) {
                ++offStep;
            }
            if (i > 0 && output[i] == output[i - 2]) {
                ++held;
            }
        }
        if (mode == CfxMode::Crush) {
            EXPECT_EQ(0, offStep);
            EXPECT_GT(held, 0);
        } else {
            // Filter mode at the same spot is the untouched sine.
            EXPECT_GT(offStep, 0);
            EXPECT_EQ(0, held);
        }
    }
}

// Crush runs ahead of the filter, so at a stop the deck is crushed, not
// silenced: a tone the low-pass lets through keeps most of its level.
TEST_F(CfxFilterEffectTest, CrushKeepsTheLevelAtTheStop) {
    const double filtered = rms(render(CfxMode::Filter, 0.0, 50.0, 40));
    const double crushed = rms(render(CfxMode::Crush, 0.0, 50.0, 40));
    EXPECT_GT(filtered, 0.25);
    EXPECT_GT(crushed, 0.5 * filtered);
}

// Turned left, Filter is a low-pass that lets deep bass through, while Sweep
// is a band whose high-pass removes it.
TEST_F(CfxFilterEffectTest, SweepCutsBelowItsBand) {
    const double filtered = rms(render(CfxMode::Filter, 0.0, 20.0, 40));
    const double swept = rms(render(CfxMode::Sweep, 0.0, 20.0, 40));
    EXPECT_GT(filtered, 0.25);
    EXPECT_LT(swept, 0.3 * filtered);
}

// Turned right, Filter is a high-pass that lets the top through, while
// Sweep's band stops below it.
TEST_F(CfxFilterEffectTest, SweepCutsAboveItsBand) {
    const double filtered = rms(render(CfxMode::Filter, 1.0, 19000.0));
    const double swept = rms(render(CfxMode::Sweep, 1.0, 19000.0));
    EXPECT_GT(filtered, 0.25);
    EXPECT_LT(swept, 0.3 * filtered);
}

} // namespace

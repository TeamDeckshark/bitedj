#include "effects/backends/builtin/cfxfiltereffect.h"

#include <cmath>

#include "effects/backends/effectmanifest.h"
#include "effects/cfxmode.h"
#include "engine/effects/engineeffectparameter.h"
#include "engine/filters/enginefilterbiquad1.h"
#include "util/math.h"
#include "util/sample.h"

namespace {
using CfxCurve::kBypassHighCorner;
using CfxCurve::kBypassLowCorner;
constexpr double kDefaultQ = 2.0;
constexpr double kLowPassMinimum = 100.0;
constexpr double kLowPassMaximum = 12000.0;
constexpr double kLowPassCurveExponent = 2.75;
constexpr double kLowPassBypassPosition = 59.0 / 64.0;
constexpr double kHighPassMaximum = 7000.0;
constexpr double kHighPassCurveExponent = 3.0;

// A single Q=2 biquad with these curves fits two measured CFX Filter
// passes with median response errors of 1.28 dB (LPF) and 1.18 dB (HPF).
double lowPassCutoff(double position) {
    position = math_clamp(position, 0.0, 1.0);
    if (position >= kLowPassBypassPosition) {
        return kBypassLowCorner;
    }
    const double shapedPosition = std::pow(position, kLowPassCurveExponent);
    return math_min(kLowPassMinimum +
                    (kBypassLowCorner - kLowPassMinimum) * shapedPosition,
            kLowPassMaximum);
}

double highPassCutoff(double position) {
    position = math_clamp(position, 0.0, 1.0);
    const double shapedPosition = std::pow(position, kHighPassCurveExponent);
    return kBypassHighCorner +
            (kHighPassMaximum - kBypassHighCorner) * shapedPosition;
}

// Below this fader gain a frame says nothing about the music: Crush holds
// its last frame (which the fader then silences) instead of dividing by it.
constexpr CSAMPLE_GAIN kCrushMinFaderGain = 1.0f / 4096.0f;

// Bit-crushes and downsamples interleaved stereo. `amount` > 0.
//
// The QuickEffect runs after the fader, so the input is the music times the
// fader's gain. Crush quantizes the music as it was before the fader and
// applies the gain to what it keeps, so the steps are the same at any fader
// level and a fade-out fades instead of cutting off. Nothing is clamped:
// float samples above full scale keep their steps, and limiting the mix is
// the main output's job, as with any loud track.
void crush(CFXFilterGroupState* pState,
        const CSAMPLE* pIn,
        CSAMPLE* pOut,
        const mixxx::EngineParameters& engineParameters,
        const GroupFeatureState& groupFeatures,
        double amount) {
    const double rate = CfxCurve::crushRate(amount);
    // Steps either side of zero; float samples carry the sign themselves.
    const auto scale = static_cast<CSAMPLE>(
            std::pow(2.0, CfxCurve::crushBitDepth(amount) - 1.0));
    const GroupFeatureFaderGain faderGain =
            groupFeatures.fader_gain.value_or(GroupFeatureFaderGain{1.0f, 1.0f});
    const SINT frames = engineParameters.framesPerBuffer();
    const CSAMPLE_GAIN gainStep = frames > 1
            ? (faderGain.current - faderGain.previous) / static_cast<CSAMPLE_GAIN>(frames - 1)
            : 0.0f;
    for (SINT frame = 0; frame < frames; ++frame) {
        const SINT i = frame * engineParameters.channelCount();
        const CSAMPLE_GAIN gain = faderGain.previous + gainStep * frame;
        pState->m_crushAccumulator += rate;
        if (pState->m_crushAccumulator >= 1.0) {
            pState->m_crushAccumulator -= 1.0;
            if (gain >= kCrushMinFaderGain) {
                pState->m_crushHoldL = std::round(pIn[i] / gain * scale) / scale;
                pState->m_crushHoldR = std::round(pIn[i + 1] / gain * scale) / scale;
            }
        }
        pOut[i] = pState->m_crushHoldL * gain;
        pOut[i + 1] = pState->m_crushHoldR * gain;
    }
}
} // namespace

QString CFXFilterEffect::getId() {
    return QStringLiteral("us.bitedj.effects.cfxfilter");
}

EffectManifestPointer CFXFilterEffect::getManifest() {
    EffectManifestPointer pManifest(new EffectManifest());
    pManifest->setId(getId());
    pManifest->setName(QObject::tr("CFX Filter"));
    pManifest->setShortName(QObject::tr("CFX Filter"));
    pManifest->setAuthor("The BiteDJ Team");
    pManifest->setVersion("1.0");
    pManifest->setDescription(
            QObject::tr("A resonant high-pass/low-pass filter modeled from rekordbox "
                        "CFX measurements. Its mode turns it into a "
                        "bit crusher or a band-pass sweep."));
    pManifest->setEffectRampsFromDry(true);
    pManifest->setMetaknobDefault(0.5);

    EffectManifestParameterPointer lpf = pManifest->addParameter();
    lpf->setId("lpf");
    lpf->setName(QObject::tr("Low Pass Filter Position"));
    lpf->setShortName(QObject::tr("LPF"));
    lpf->setDescription(QObject::tr("Measured low-pass filter knob position"));
    lpf->setValueScaler(EffectManifestParameter::ValueScaler::Linear);
    lpf->setUnitsHint(EffectManifestParameter::UnitsHint::Unknown);
    lpf->setDefaultLinkType(EffectManifestParameter::LinkType::LinkedLeft);
    lpf->setNeutralPointOnScale(1.0);
    lpf->setRange(0.0, 1.0, 1.0);

    EffectManifestParameterPointer q = pManifest->addParameter();
    q->setId("q");
    q->setName(QObject::tr("Resonance"));
    q->setShortName(QObject::tr("Q"));
    q->setDescription(QObject::tr("Resonance at the filter cutoff"));
    q->setValueScaler(EffectManifestParameter::ValueScaler::Linear);
    q->setUnitsHint(EffectManifestParameter::UnitsHint::Unknown);
    q->setRange(0.707106781, kDefaultQ, 3.0);

    EffectManifestParameterPointer hpf = pManifest->addParameter();
    hpf->setId("hpf");
    hpf->setName(QObject::tr("High Pass Filter Position"));
    hpf->setShortName(QObject::tr("HPF"));
    hpf->setDescription(QObject::tr("Measured high-pass filter knob position"));
    hpf->setValueScaler(EffectManifestParameter::ValueScaler::Linear);
    hpf->setUnitsHint(EffectManifestParameter::UnitsHint::Unknown);
    hpf->setDefaultLinkType(EffectManifestParameter::LinkType::LinkedRight);
    hpf->setNeutralPointOnScale(0.0);
    hpf->setRange(0.0, 0.0, 1.0);

    // A button parameter, so each deck's QuickEffect has its own:
    // button_parameter1 on [QuickEffectRack1_[ChannelN]_Effect1].
    EffectManifestParameterPointer mode = pManifest->addParameter();
    mode->setId("mode");
    mode->setName(QObject::tr("CFX Mode"));
    mode->setShortName(QObject::tr("Mode"));
    mode->setDescription(QObject::tr(
            "What the knob does: filter, filter with a bit crusher, or a "
            "band-pass sweep."));
    mode->setValueScaler(EffectManifestParameter::ValueScaler::Toggle);
    mode->setRange(0, CfxCurve::kModeDefault, CfxCurve::kModeCount - 1);
    mode->appendStep(qMakePair(QObject::tr("Filter"), static_cast<int>(CfxMode::Filter)));
    mode->appendStep(qMakePair(QObject::tr("Crush"), static_cast<int>(CfxMode::Crush)));
    mode->appendStep(qMakePair(QObject::tr("Sweep"), static_cast<int>(CfxMode::Sweep)));

    return pManifest;
}

CFXFilterGroupState::CFXFilterGroupState(
        const mixxx::EngineParameters& engineParameters)
        : EffectState(engineParameters),
          m_buffer(engineParameters.samplesPerBuffer()),
          m_crushBuffer(engineParameters.samplesPerBuffer()),
          m_pLowFilter(new EngineFilterBiquad1Low(
                  engineParameters.sampleRate(), kBypassLowCorner, kDefaultQ, true)),
          m_pHighFilter(new EngineFilterBiquad1High(
                  engineParameters.sampleRate(), kBypassHighCorner, kDefaultQ, true)),
          m_loFreq(kBypassLowCorner),
          m_q(kDefaultQ),
          m_hiFreq(kBypassHighCorner),
          m_crushHoldL(0),
          m_crushHoldR(0),
          m_crushAccumulator(1.0) {
}

CFXFilterGroupState::~CFXFilterGroupState() noexcept {
    delete m_pLowFilter;
    delete m_pHighFilter;
}

void CFXFilterEffect::loadEngineEffectParameters(
        const QMap<QString, EngineEffectParameterPointer>& parameters) {
    m_pLPF = parameters.value("lpf");
    m_pQ = parameters.value("q");
    m_pHPF = parameters.value("hpf");
    m_pMode = parameters.value("mode");
}

void CFXFilterEffect::processChannel(
        CFXFilterGroupState* pState,
        const CSAMPLE* pInput,
        CSAMPLE* pOutput,
        const mixxx::EngineParameters& engineParameters,
        const EffectEnableState enableState,
        const GroupFeatureState& groupFeatures) {
    const double lpfPosition =
            enableState == EffectEnableState::Disabling ? 1.0 : m_pLPF->value();
    const double hpfPosition =
            enableState == EffectEnableState::Disabling ? 0.0 : m_pHPF->value();
    const double q = m_pQ->value();
    const CfxMode mode = CfxCurve::modeFromParameterValue(m_pMode->value());

    // lpf runs from 1 at the detent to 0 at the left stop, hpf from 0 at the
    // detent to 1 at the right stop: how far the knob is turned each way.
    double lpf;
    double hpf;
    if (mode == CfxMode::Sweep) {
        const CfxCurve::Band band = CfxCurve::sweepBand(1.0 - lpfPosition, hpfPosition);
        lpf = band.lowPassHz;
        hpf = band.highPassHz;
    } else {
        lpf = lowPassCutoff(lpfPosition);
        hpf = highPassCutoff(hpfPosition);
    }

    // Crush goes ahead of the filters, so it works on the full-level signal
    // (after them, a filter at its stop leaves too little for 4 bits to
    // keep) and the filters shape the harmonics it adds. It writes its own
    // buffer: the filters' bypass crossfade blends their output with their
    // input, so the two must not be the same buffer.
    const double crushAmount = mode == CfxMode::Crush
            ? CfxCurve::crushAmount(math_max(1.0 - lpfPosition, hpfPosition))
            : 0.0;
    if (crushAmount > 0.0) {
        crush(pState,
                pInput,
                pState->m_crushBuffer.data(),
                engineParameters,
                groupFeatures,
                crushAmount);
        pInput = pState->m_crushBuffer.data();
    } else {
        pState->m_crushAccumulator = 1.0;
    }

    if (pState->m_loFreq != lpf || pState->m_q != q) {
        pState->m_pLowFilter->setFrequencyCorners(engineParameters.sampleRate(),
                lpf,
                q);
    }
    if (pState->m_hiFreq != hpf || pState->m_q != q) {
        pState->m_pHighFilter->setFrequencyCorners(engineParameters.sampleRate(),
                hpf,
                q);
    }

    const bool lpfEnabled = lpf < kBypassLowCorner;
    const bool hpfEnabled = hpf > kBypassHighCorner;
    const CSAMPLE* pLpfInput = pState->m_buffer.data();
    CSAMPLE* pHpfOutput = pState->m_buffer.data();
    if (!lpfEnabled && pState->m_loFreq >= kBypassLowCorner) {
        pHpfOutput = pOutput;
        pLpfInput = pHpfOutput;
    }

    if (hpfEnabled) {
        pState->m_pHighFilter->process(
                pInput, pHpfOutput, engineParameters.samplesPerBuffer());
    } else if (pState->m_hiFreq > kBypassHighCorner) {
        pState->m_pHighFilter->processAndPauseFilter(
                pInput, pHpfOutput, engineParameters.samplesPerBuffer());
    } else {
        pLpfInput = pInput;
    }

    if (lpfEnabled) {
        pState->m_pLowFilter->process(
                pLpfInput, pOutput, engineParameters.samplesPerBuffer());
    } else if (pState->m_loFreq < kBypassLowCorner) {
        pState->m_pLowFilter->processAndPauseFilter(
                pLpfInput, pOutput, engineParameters.samplesPerBuffer());
    } else if (pLpfInput == pInput && pOutput != pInput) {
        SampleUtil::copy(pOutput, pInput, engineParameters.samplesPerBuffer());
    }

    pState->m_loFreq = lpf;
    pState->m_q = q;
    pState->m_hiFreq = hpf;
}

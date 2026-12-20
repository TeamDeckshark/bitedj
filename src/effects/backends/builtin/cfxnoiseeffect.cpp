#include "effects/backends/builtin/cfxnoiseeffect.h"

#include "effects/backends/effectmanifest.h"
#include "engine/effects/engineeffectparameter.h"

namespace {
// Scales a 32-bit random value to -1 .. 1.
constexpr float kNoiseScale = 1.0f / 2147483648.0f;

inline float nextNoise(std::uint32_t* pSeed) {
    std::uint32_t x = *pSeed;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    *pSeed = x;
    return static_cast<float>(static_cast<std::int32_t>(x)) * kNoiseScale;
}
} // anonymous namespace

// static
QString CFXNoiseEffect::getId() {
    return QStringLiteral("us.bitedj.effects.cfxnoise");
}

// static
EffectManifestPointer CFXNoiseEffect::getManifest() {
    EffectManifestPointer pManifest(new EffectManifest());
    pManifest->setId(getId());
    pManifest->setName(QObject::tr("CFX Noise"));
    pManifest->setShortName(QObject::tr("CFX Noise"));
    pManifest->setAuthor("The BiteDJ Team");
    pManifest->setVersion("1.0");
    pManifest->setDescription(QObject::tr(
            "Adds white noise on top of the music, below its level and "
            "following the channel fader."));
    pManifest->setEffectRampsFromDry(true);
    pManifest->setMetaknobDefault(0.5);

    EffectManifestParameterPointer amount = pManifest->addParameter();
    amount->setId("amount");
    amount->setName(QObject::tr("Amount"));
    amount->setShortName(QObject::tr("Amount"));
    amount->setDescription(QObject::tr("How much noise is added"));
    amount->setValueScaler(EffectManifestParameter::ValueScaler::Linear);
    amount->setUnitsHint(EffectManifestParameter::UnitsHint::Unknown);
    amount->setDefaultLinkType(EffectManifestParameter::LinkType::LinkedLeftRight);
    amount->setRange(0.0, 0.0, 1.0);

    return pManifest;
}

void CFXNoiseEffect::loadEngineEffectParameters(
        const QMap<QString, EngineEffectParameterPointer>& parameters) {
    m_pAmount = parameters.value(QStringLiteral("amount"));
}

void CFXNoiseEffect::processChannel(
        CFXNoiseGroupState* pState,
        const CSAMPLE* pInput,
        CSAMPLE* pOutput,
        const mixxx::EngineParameters& engineParameters,
        const EffectEnableState enableState,
        const GroupFeatureState& groupFeatures) {
    const GroupFeatureFaderGain faderGain =
            groupFeatures.fader_gain.value_or(GroupFeatureFaderGain{1.0f, 1.0f});
    // Squared, so the first part of the knob's travel adds noise gently.
    const auto amount = static_cast<CSAMPLE_GAIN>(m_pAmount->value());
    const CSAMPLE_GAIN level = enableState == EffectEnableState::Disabling
            ? 0.0f
            : amount * amount * kMaxLevel;

    const SINT frames = engineParameters.framesPerBuffer();
    const SINT channels = engineParameters.channelCount();
    const CSAMPLE_GAIN step = frames > 1 ? 1.0f / static_cast<CSAMPLE_GAIN>(frames - 1) : 0.0f;
    for (SINT frame = 0; frame < frames; ++frame) {
        const CSAMPLE_GAIN t = step * frame;
        const CSAMPLE_GAIN gain =
                (pState->m_previousLevel + (level - pState->m_previousLevel) * t) *
                (faderGain.previous + (faderGain.current - faderGain.previous) * t);
        for (SINT channel = 0; channel < channels; ++channel) {
            const SINT i = frame * channels + channel;
            pOutput[i] = pInput[i] + (gain > 0.0f ? nextNoise(&pState->m_seed) * gain : 0.0f);
        }
    }
    pState->m_previousLevel = level;
}

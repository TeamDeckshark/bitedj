// Smart CFX, after rekordbox's: one switch turns every deck's CFX knob from
// the deck's own CFX to one preset, and back.
#include "effects/smartcfx.h"

#include <gtest/gtest.h>

#include <cmath>
#include <vector>

#include "control/controlobject.h"
#include "effects/backends/builtin/cfxfiltereffect.h"
#include "effects/chains/quickeffectchain.h"
#include "effects/effectslot.h"
#include "effects/effectsmanager.h"
#include "effects/presets/effectchainpreset.h"
#include "effects/presets/effectpreset.h"
#include "engine/channelhandle.h"
#include "engine/effects/engineeffectsmanager.h"
#include "engine/effects/groupfeaturestate.h"
#include "test/mixxxtest.h"

namespace {

const QString kDeck1 = QStringLiteral("[Channel1]");
const QString kDeck2 = QStringLiteral("[Channel2]");

class SmartCfxTest : public MixxxTest {
  protected:
    void SetUp() override {
        m_pFactory = std::make_shared<ChannelHandleFactory>();
        m_pEffectsManager = std::make_unique<EffectsManager>(config(), m_pFactory);
        ChannelHandleAndGroup output(
                m_pFactory->getOrCreateHandle("[MasterOutput]"), "[MasterOutput]");
        m_pEffectsManager->registerOutputChannel(output);
        m_pEffectsManager->registerInputChannel(output);
        ChannelHandleAndGroup deck1(m_pFactory->getOrCreateHandle(kDeck1), kDeck1);
        m_pEffectsManager->registerInputChannel(deck1);
        m_pEffectsManager->addDeck(deck1);
        m_pEffectsManager->setup();
    }

    void TearDown() override {
        m_pEffectsManager.reset();
    }

    void addDeck2() {
        ChannelHandleAndGroup deck2(m_pFactory->getOrCreateHandle(kDeck2), kDeck2);
        m_pEffectsManager->registerInputChannel(deck2);
        m_pEffectsManager->addDeck(deck2);
    }

    static double get(const QString& item) {
        return ControlObject::get(ConfigKey(SmartCfx::kGroup, item));
    }
    static void set(const QString& item, double value) {
        ControlObject::set(ConfigKey(SmartCfx::kGroup, item), value);
    }

    QuickEffectChainPointer chain(const QString& deck) const {
        return m_pEffectsManager->getQuickEffectChain(deck);
    }
    static double cfxMode(const QString& deck) {
        return ControlObject::get(ConfigKey(
                QuickEffectChain::formatEffectSlotGroup(deck, 0),
                QStringLiteral("button_parameter1")));
    }
    static void setCfxMode(const QString& deck, double mode) {
        ControlObject::set(ConfigKey(
                                   QuickEffectChain::formatEffectSlotGroup(deck, 0),
                                   QStringLiteral("button_parameter1")),
                mode);
    }

    std::shared_ptr<ChannelHandleFactory> m_pFactory;
    std::unique_ptr<EffectsManager> m_pEffectsManager;
};

// Every preset ships, in the order the skin labels them, and every effect
// in it is one this build has.
TEST_F(SmartCfxTest, EveryPresetLoads) {
    const QStringList& names = SmartCfx::presetNames();
    ASSERT_EQ(names.size(), get("num_presets"));
    const SmartCfx& smartCfx = *m_pEffectsManager->smartCfx();
    for (int i = 0; i < names.size(); ++i) {
        const auto pPreset = smartCfx.presetAt(i);
        ASSERT_TRUE(pPreset) << names.at(i).toStdString();
        EXPECT_EQ(names.at(i), pPreset->name());
        for (const auto& pEffect : pPreset->effectPresets()) {
            if (pEffect->isEmpty()) {
                continue;
            }
            EXPECT_TRUE(m_pEffectsManager->getBackendManager()->getManifest(
                    pEffect->id(), pEffect->backendType()))
                    << names.at(i).toStdString() << ": " << pEffect->id().toStdString();
        }
    }
}

// Every preset is quiet at the centre detent: what plays there is the
// effects' neutral, so switching Smart CFX on with the knob centred changes
// nothing until the knob turns. Here: each preset follows the knob at all.
TEST_F(SmartCfxTest, EveryPresetIsLinkedToTheKnob) {
    const SmartCfx& smartCfx = *m_pEffectsManager->smartCfx();
    for (int i = 0; i < smartCfx.numPresets(); ++i) {
        int linked = 0;
        for (const auto& pEffect : smartCfx.presetAt(i)->effectPresets()) {
            for (const auto& parameter : pEffect->getParameterPresets()) {
                if (parameter.linkType() != EffectManifestParameter::LinkType::None) {
                    ++linked;
                }
            }
        }
        EXPECT_GT(linked, 0) << SmartCfx::presetNames().at(i).toStdString();
    }
}

// With the knob at its centre detent, every preset leaves the deck as it
// was: turning Smart CFX on with the knob centred changes nothing until the
// knob turns. Run through the engine as a playing deck's QuickEffect is,
// with a tone, and compared after the effects have settled.
TEST_F(SmartCfxTest, EveryPresetIsNeutralAtTheCentre) {
    constexpr unsigned int kFrames = 1024;
    constexpr unsigned int kSamples = 2 * kFrames;
    constexpr int kSettleBuffers = 40;
    constexpr int kCheckedBuffers = 8;
    const auto sampleRate = mixxx::audio::SampleRate(44100);
    EngineEffectsManager* pEngine = m_pEffectsManager->getEngineEffectsManager();
    const ChannelHandle deck = m_pFactory->getOrCreateHandle(kDeck1);
    const ChannelHandle output = m_pFactory->getOrCreateHandle("[MasterOutput]");
    ASSERT_DOUBLE_EQ(0.5, chain(kDeck1)->getSuperParameter());

    set("enabled", 1.0);
    unsigned long frame = 0;
    // The largest difference from the input over the last buffers, with the
    // knob at `knob`.
    const auto difference = [&](double knob) {
        chain(kDeck1)->setSuperParameter(knob, true);
        double worst = 0.0;
        for (int buffer = 0; buffer < kSettleBuffers + kCheckedBuffers; ++buffer) {
            pEngine->onCallbackStart();
            std::vector<CSAMPLE> input(kSamples);
            for (unsigned int i = 0; i < kSamples; i += 2, ++frame) {
                const auto sample = static_cast<CSAMPLE>(
                        0.5 * std::sin(2.0 * M_PI * 440.0 * frame / sampleRate.value()));
                input[i] = sample;
                input[i + 1] = sample;
            }
            std::vector<CSAMPLE> processed = input;
            pEngine->processPostFaderInPlace(
                    deck, output, processed.data(), kSamples, sampleRate, GroupFeatureState());
            if (buffer >= kSettleBuffers) {
                for (unsigned int i = 0; i < kSamples; ++i) {
                    worst = std::max(worst, static_cast<double>(std::abs(processed[i] - input[i])));
                }
            }
        }
        return worst;
    };
    for (int preset = 0; preset < static_cast<int>(get("num_presets")); ++preset) {
        set("preset", preset);
        ASSERT_EQ(SmartCfx::presetNames().at(preset), chain(kDeck1)->presetName());
        const std::string name = SmartCfx::presetNames().at(preset).toStdString();
        EXPECT_LT(difference(0.5), 1e-4) << name;
        // And the deck does go through it: at a stop the preset is heard.
        EXPECT_GT(difference(1.0), 1e-2) << name;
        EXPECT_GT(difference(0.0), 1e-2) << name;
        chain(kDeck1)->setSuperParameter(0.5, true);
    }
}

TEST_F(SmartCfxTest, OnLoadsThePresetOnEveryDeckAndOffBringsTheDeckBack) {
    addDeck2();
    setCfxMode(kDeck1, 1.0);
    setCfxMode(kDeck2, 2.0);
    chain(kDeck1)->setSuperParameter(0.2, true);

    set("preset", 2.0);
    set("enabled", 1.0);

    EXPECT_EQ(1.0, get("enabled"));
    EXPECT_EQ(SmartCfx::presetNames().at(2), chain(kDeck1)->presetName());
    EXPECT_EQ(SmartCfx::presetNames().at(2), chain(kDeck2)->presetName());
    // The knob did not jump.
    EXPECT_DOUBLE_EQ(0.2, chain(kDeck1)->getSuperParameter());

    set("enabled", 0.0);

    EXPECT_EQ(QStringLiteral("CFX Filter"), chain(kDeck1)->presetName());
    EXPECT_EQ(CFXFilterEffect::getId(), chain(kDeck1)->getEffectSlot(0)->id());
    EXPECT_EQ(1.0, cfxMode(kDeck1));
    EXPECT_EQ(2.0, cfxMode(kDeck2));
    EXPECT_DOUBLE_EQ(0.2, chain(kDeck1)->getSuperParameter());
}

TEST_F(SmartCfxTest, PresetChangeWhileOnReloadsEveryDeck) {
    set("enabled", 1.0);
    set("next_preset", 1.0);
    set("next_preset", 0.0);
    EXPECT_EQ(1.0, get("preset"));
    EXPECT_EQ(SmartCfx::presetNames().at(1), chain(kDeck1)->presetName());

    // Off again still comes back to the deck's own chain, not the first
    // preset the deck had under Smart CFX.
    set("enabled", 0.0);
    EXPECT_EQ(QStringLiteral("CFX Filter"), chain(kDeck1)->presetName());
}

TEST_F(SmartCfxTest, PresetStepsWrapAndAreKept) {
    const int count = static_cast<int>(get("num_presets"));
    set("prev_preset", 1.0);
    EXPECT_EQ(count - 1, get("preset"));
    set("next_preset", 1.0);
    EXPECT_EQ(0.0, get("preset"));
    set("preset", 3.0);
    EXPECT_EQ(3, config()->getValue(ConfigKey(SmartCfx::kGroup, "preset"), -1));
}

TEST_F(SmartCfxTest, DeckAddedWhileOnJoinsIn) {
    set("enabled", 1.0);
    addDeck2();
    EXPECT_EQ(SmartCfx::presetNames().at(0), chain(kDeck2)->presetName());
    set("enabled", 0.0);
    EXPECT_EQ(CFXFilterEffect::getId(), chain(kDeck2)->getEffectSlot(0)->id());
}

} // namespace

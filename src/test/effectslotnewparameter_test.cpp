// An effect that gains a parameter keeps working with presets saved before
// it existed: the chain presets copied into the settings folder and every
// deck's state in effects.xml. A parameter the preset never mentions loads
// into a slot like any other; one the preset lists as hidden stays hidden.
#include <gtest/gtest.h>

#include <QDomDocument>

#include "control/controlobject.h"
#include "effects/backends/builtin/cfxfiltereffect.h"
#include "effects/chains/quickeffectchain.h"
#include "effects/effectparameter.h"
#include "effects/effectslot.h"
#include "effects/effectsmanager.h"
#include "effects/presets/effectpreset.h"
#include "engine/channelhandle.h"
#include "test/mixxxtest.h"

namespace {

// CFX Filter as it was saved before it had a "mode" parameter, with Q
// hidden by the DJ.
const QString kOldCfxPreset = QStringLiteral(
        "<Effect>"
        "<MetaParameterValue>0.5</MetaParameterValue>"
        "<Id>us.bitedj.effects.cfxfilter</Id>"
        "<BackendType>Built-In</BackendType>"
        "<Parameters>"
        "<Parameter><Id>lpf</Id><Value>1</Value><LinkType>LINKED_LEFT</LinkType>"
        "<LinkInversion>0</LinkInversion><Hidden>0</Hidden></Parameter>"
        "<Parameter><Id>q</Id><Value>2</Value><LinkType>NONE</LinkType>"
        "<LinkInversion>0</LinkInversion><Hidden>1</Hidden></Parameter>"
        "<Parameter><Id>hpf</Id><Value>0</Value><LinkType>LINKED_RIGHT</LinkType>"
        "<LinkInversion>0</LinkInversion><Hidden>0</Hidden></Parameter>"
        "</Parameters>"
        "</Effect>");

class EffectSlotNewParameterTest : public MixxxTest {
  protected:
    void SetUp() override {
        m_pFactory = std::make_shared<ChannelHandleFactory>();
        m_pEffectsManager = std::make_unique<EffectsManager>(config(), m_pFactory);
        ChannelHandleAndGroup output(
                m_pFactory->getOrCreateHandle("[MasterOutput]"), "[MasterOutput]");
        ChannelHandleAndGroup deck(m_pFactory->getOrCreateHandle("[Channel1]"), "[Channel1]");
        m_pEffectsManager->registerOutputChannel(output);
        m_pEffectsManager->registerInputChannel(output);
        m_pEffectsManager->registerInputChannel(deck);
        m_pEffectsManager->setup();
        m_pEffectsManager->addDeck(deck);
        const auto pChain = m_pEffectsManager->getQuickEffectChain("[Channel1]");
        ASSERT_TRUE(pChain);
        m_pSlot = pChain->getEffectSlot(0);
        ASSERT_TRUE(m_pSlot);
    }

    void TearDown() override {
        m_pSlot.reset();
        m_pEffectsManager.reset();
    }

    double get(const QString& item) const {
        return ControlObject::get(ConfigKey(m_pSlot->getGroup(), item));
    }

    std::shared_ptr<ChannelHandleFactory> m_pFactory;
    std::unique_ptr<EffectsManager> m_pEffectsManager;
    EffectSlotPointer m_pSlot;
};

TEST_F(EffectSlotNewParameterTest, ParameterMissingFromPresetIsLoaded) {
    QDomDocument doc;
    ASSERT_TRUE(doc.setContent(kOldCfxPreset));
    m_pSlot->loadEffectFromPreset(
            EffectPresetPointer(new EffectPreset(doc.documentElement())));
    ASSERT_EQ(CFXFilterEffect::getId(), m_pSlot->id());

    // "mode" is not in the preset: it is loaded, so the deck's CFX button
    // drives the effect.
    EXPECT_EQ(1.0, get("button_parameter1_loaded"));
    // Q is in the preset as hidden: still hidden, so only lpf and hpf have
    // knob slots.
    EXPECT_EQ(1.0, get("parameter1_loaded"));
    EXPECT_EQ(1.0, get("parameter2_loaded"));
    EXPECT_EQ(0.0, get("parameter3_loaded"));
}

// A deck's default QuickEffect is the CFX Filter with its mode on a button
// slot, and the deck's CFX button (button_parameter1) reaches the effect.
TEST_F(EffectSlotNewParameterTest, DefaultQuickEffectModeFollowsItsButton) {
    ASSERT_EQ(CFXFilterEffect::getId(), m_pSlot->id());
    ASSERT_EQ(1.0, get("button_parameter1_loaded"));

    ControlObject::set(ConfigKey(m_pSlot->getGroup(), "button_parameter1"), 2.0);

    double mode = -1.0;
    for (const auto& pParameter :
            m_pSlot->getLoadedParameters().value(EffectParameterType::Button)) {
        if (pParameter->manifest()->id() == QStringLiteral("mode")) {
            mode = pParameter->getValue();
        }
    }
    EXPECT_EQ(2.0, mode);
}

} // namespace

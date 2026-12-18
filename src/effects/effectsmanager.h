#pragma once

#include <QHash>
#include <QList>
#include <QByteArray>
#include <QElapsedTimer>
#include <QSet>
#include <QTimer>

#include "control/controlpotmeter.h"
#include "control/controlproxy.h"
#include "control/controlpushbutton.h"
#include "effects/backends/effectsbackendmanager.h"
#include "effects/presets/effectchainpresetmanager.h"
#include "engine/channelhandle.h"
#include "preferences/usersettings.h"
#include "util/class.h"

class EngineEffectsManager;
class SmartCfx;

/// EffectsManager initializes and shuts down the effects system. It creates and
/// destroys a fixed set of StandardEffectChains on Mixxx startup/shutdown
/// and creates a QuickEffectChain and EqualizerEffectChain when
/// PlayerManager creates decks. It also initializes a handful of sub-manager classes
/// responsible for specific parts of the effects system.
class EffectsManager {
  public:
    EffectsManager(UserSettingsPointer pConfig,
            std::shared_ptr<ChannelHandleFactory> pChannelHandleFactory);

    virtual ~EffectsManager();

    void setup();
    void addDeck(const ChannelHandleAndGroup& deckHandleGroup);

    void loadDefaultEqsAndQuickEffects();

    EffectChainPointer getEffectChain(const QString& group) const;
    EqualizerEffectChainPointer getEqualizerEffectChain(
            const QString& deckGroupName) const {
        return m_equalizerEffectChains.value(deckGroupName);
    }
    QuickEffectChainPointer getQuickEffectChain(
            const QString& deckGroupName) const {
        return m_quickEffectChains.value(deckGroupName);
    }
    /// <deck group, QuickEffect chain>
    const QHash<QString, QuickEffectChainPointer>& quickEffectChains() const {
        return m_quickEffectChains;
    }
    EffectChainPointer getStandardEffectChain(int unitNumber) const;
    /// Null until setup().
    SmartCfx* smartCfx() const {
        return m_pSmartCfx.get();
    }
    EffectChainPointer getOutputEffectChain() const;

    EngineEffectsManager* getEngineEffectsManager() const {
        // Must only be called from Engine classes which have a shorter
        // lifetime than this EffectsManager. See CoreServices::finalize()
        return m_pEngineEffectsManager.get();
    }

    const ChannelHandle getMainHandle() const {
        return m_pChannelHandleFactory->getOrCreateHandle("[Master]");
    }

    const EffectChainPresetManagerPointer getChainPresetManager() const {
        return m_pChainPresetManager;
    }
    const EffectPresetManagerPointer getEffectPresetManager() const {
        return m_pEffectPresetManager;
    }

    const EffectsBackendManagerPointer getBackendManager() const {
        return m_pBackendManager;
    }

    const VisibleEffectsListPointer getVisibleEffectsList() const {
        return m_pVisibleEffectsList;
    }

    void registerInputChannel(const ChannelHandleAndGroup& handle_group);
    const QSet<ChannelHandleAndGroup>& registeredInputChannels() const {
        return m_registeredInputChannels;
    }

    void registerOutputChannel(const ChannelHandleAndGroup& handle_group);
    const QSet<ChannelHandleAndGroup>& registeredOutputChannels() const {
        return m_registeredOutputChannels;
    }

    bool isAdoptMetaknobSettingEnabled() const;

  private:
    void addStandardEffectChains();
    void addOutputEffectChain();

    void addEqualizerEffectChain(const ChannelHandleAndGroup& deckHandleGroup);
    void addQuickEffectChain(const ChannelHandleAndGroup& deckHandleGroup);

    void readEffectsXml();
    void readEffectsXmlSingleDeck(const QString& deckGroup);
    void saveEffectsXml();
    // Bite DJ: saveEffectsXml() writes only when the state differs from the
    // file as last read or written. effectsXml() is that state as the file
    // would hold it; writeEffectsXml() replaces the file atomically.
    QByteArray effectsXml();
    bool writeEffectsXml(const QByteArray& xml);

    QSet<ChannelHandleAndGroup> m_registeredInputChannels;
    QSet<ChannelHandleAndGroup> m_registeredOutputChannels;
    UserSettingsPointer m_pConfig;
    QHash<QString, EffectChainPointer> m_effectChainSlotsByGroup;

    QList<StandardEffectChainPointer> m_standardEffectChains;
    OutputEffectChainPointer m_outputEffectChain;
    // These two store <deck group, effect chain pointer>
    QHash<QString, EqualizerEffectChainPointer> m_equalizerEffectChains;
    QHash<QString, QuickEffectChainPointer> m_quickEffectChains;

    EffectsBackendManagerPointer m_pBackendManager;
    std::shared_ptr<ChannelHandleFactory> m_pChannelHandleFactory;

    std::unique_ptr<EngineEffectsManager> m_pEngineEffectsManager;
    EffectsMessengerPointer m_pMessenger;
    VisibleEffectsListPointer m_pVisibleEffectsList;
    EffectPresetManagerPointer m_pEffectPresetManager;
    EffectChainPresetManagerPointer m_pChainPresetManager;

    // ControlObjects for Equalizers' frequencies
    // TODO: replace these with effect parameters that are hidden by default
    ControlPotmeter m_loEqFreq;
    ControlPotmeter m_hiEqFreq;

    // [BiteDJ],eq_mode — EQ vs Isolator knob response, see effects/eqmode.h.
    // Owned here because the EQ processors poll it from the audio thread and
    // are instantiated during setup(), well before SystemSettings comes up;
    // creating it any later would leave those proxies pointing at nothing.
    std::unique_ptr<ControlPushButton> m_pEqMode;

    // Bite DJ: [SmartCFX], created in setup() once the QuickEffect chains
    // are loaded. See effects/smartcfx.h.
    std::unique_ptr<SmartCfx> m_pSmartCfx;

    // The master Graphic EQ's band gains, mirrored into mixxx.cfg as they
    // change so they survive a power-off (see setup()).
    std::vector<std::unique_ptr<ControlProxy>> m_masterEqBands;

    // This is set true when setup() is run. Then, the initial decks (their EQ
    // and QuickEffect chains) have been initialized, either with defaults or the
    // previous state read from effects.xml
    bool m_initializedFromEffectsXml;

    // Bite DJ: effects.xml as last read or written, and the timer that checks
    // the live state against it.
    QByteArray m_savedEffectsXml;
    QTimer m_effectsXmlAutoSaveTimer;
    // For the debug-level line each write logs: checks that found nothing to
    // write since the last write, and the time since it.
    int m_effectsXmlUnchangedChecks = 0;
    QElapsedTimer m_sinceEffectsXmlWrite;

    DISALLOW_COPY_AND_ASSIGN(EffectsManager);
};

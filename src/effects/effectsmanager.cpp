#include "effects/effectsmanager.h"

#include <QDir>
#include <QMetaType>
#include <QSaveFile>

#include <fcntl.h>
#include <unistd.h>

#include "effects/backends/builtin/graphiceqeffect.h"
#include "effects/chains/equalizereffectchain.h"
#include "effects/chains/outputeffectchain.h"
#include "effects/chains/quickeffectchain.h"
#include "effects/chains/standardeffectchain.h"
#include "effects/effectslot.h"
#include "effects/effectsmessenger.h"
#include "effects/eqmode.h"
#include "effects/presets/effectchainpreset.h"
#include "effects/presets/effectpresetmanager.h"
#include "effects/presets/effectxmlelements.h"
#include "effects/smartcfx.h"
#include "effects/visibleeffectslist.h"
#include "engine/effects/engineeffectsmanager.h"
#include "util/assert.h"
#include "util/logging.h"

namespace {
const unsigned int kEffectMessagePipeFifoSize = 2048;
const QString kEffectsXmlFile = QStringLiteral("effects.xml");

// Bite DJ: how often the live effects state is checked against effects.xml.
// The unit is switched off at the wall, so the stock save in the destructor
// never runs and every effect, parameter and super knob a DJ set up came back
// as it was in the last effects.xml that happened to be written. This is also
// the most a power cut can lose: changes are on the card within this long.
// A check that finds nothing changed writes nothing; turning a knob for a
// minute costs one write per interval, not one per change.
constexpr int kEffectsXmlAutoSaveIntervalMs = 5000;
} // anonymous namespace

EffectsManager::EffectsManager(
        UserSettingsPointer pConfig,
        std::shared_ptr<ChannelHandleFactory> pChannelHandleFactory)
        : m_pConfig(pConfig),
          m_pChannelHandleFactory(pChannelHandleFactory),
          m_loEqFreq(ConfigKey(kMixerProfile, kLowEqFrequency), 0., 22040),
          m_hiEqFreq(ConfigKey(kMixerProfile, kHighEqFrequency), 0., 22040),
          m_initializedFromEffectsXml(false) {
    qRegisterMetaType<EffectChainMixMode>("EffectChainMixMode");

    m_pBackendManager = EffectsBackendManagerPointer(new EffectsBackendManager());

    auto [pRequestPipe, pResponsePipe] = TwoWayMessagePipe<EffectsRequest*,
            EffectsResponse>::makeTwoWayMessagePipe(kEffectMessagePipeFifoSize,
            kEffectMessagePipeFifoSize);

    m_pMessenger = EffectsMessengerPointer(new EffectsMessenger(
            std::move(pRequestPipe)));
    m_pEngineEffectsManager = std::make_unique<EngineEffectsManager>(std::move(pResponsePipe));

    m_pEffectPresetManager = EffectPresetManagerPointer(
            new EffectPresetManager(pConfig, m_pBackendManager));

    m_pChainPresetManager = EffectChainPresetManagerPointer(
            new EffectChainPresetManager(pConfig, m_pBackendManager));

    m_pVisibleEffectsList = VisibleEffectsListPointer(new VisibleEffectsList());

    // EQ vs Isolator knob response. A toggling push button so the Levels page
    // can flip it with a plain 2-state WPushButton and a controller can be
    // mapped to it, seeded from and written back to mixxx.cfg the same way as
    // the other [BiteDJ] preferences.
    const ConfigKey eqModeKey(EqCurve::kModeGroup, EqCurve::kModeKey);
    m_pEqMode = std::make_unique<ControlPushButton>(eqModeKey);
    m_pEqMode->setButtonMode(ControlPushButton::TOGGLE);
    m_pEqMode->setStates(2);
    m_pEqMode->set(m_pConfig->getValue(eqModeKey, EqCurve::kModeDefault));
    // The control is its own context object: it outlives nothing this lambda
    // touches and dies with the EffectsManager that owns both.
    QObject::connect(m_pEqMode.get(),
            &ControlObject::valueChanged,
            m_pEqMode.get(),
            [this, eqModeKey](double value) {
                m_pConfig->setValue(eqModeKey, value != 0.0 ? 1 : 0);
            });
}

EffectsManager::~EffectsManager() {
    m_pMessenger->initiateShutdown();

    m_effectsXmlAutoSaveTimer.stop();
    saveEffectsXml();

    // The EffectChains must be deleted before the EffectsBackends in case
    // there is an LV2 effect currently loaded.
    // ~LV2GroupState calls lilv_instance_free, which will segfault if called
    // after ~LV2Backend calls lilv_world_free.
    m_equalizerEffectChains.clear();
    m_quickEffectChains.clear();
    m_standardEffectChains.clear();
    m_outputEffectChain.clear();
    m_effectChainSlotsByGroup.clear();

    m_pMessenger->processEffectsResponses();
}

void EffectsManager::setup() {
    // Add postfader effect chain slots
    addStandardEffectChains();
    addOutputEffectChain();
    // EQ and QuickEffect chain slots are initialized when PlayerManager creates decks.
    // Now read effects.xml to load defaults or restore previous states of standard
    // effect chains and QuickEffect chain, though only for decks that have been
    // created by now. For decks added later on see addDeck().
    // Note: flip this bool now so any deck potentially being added while
    // readEffectsXml() is running is also initialized.
    m_initializedFromEffectsXml = true;
    readEffectsXml();

    // Bite DJ: rekordbox-style Smart CFX over the QuickEffect chains just
    // loaded; decks added later join in addDeck().
    m_pSmartCfx = std::make_unique<SmartCfx>(m_pConfig, this);

    // The skin's Settings -> EQ page binds directly to this slot's parameter
    // COs and assumes the 8-band Graphic EQ, so the slot may never be empty
    // or hold a different main EQ.
    const auto pOutputSlot = m_outputEffectChain->getEffectSlot(0);
    VERIFY_OR_DEBUG_ASSERT(pOutputSlot) {
        return;
    }
    const EffectManifestPointer pLoadedManifest = pOutputSlot->getManifest();
    if (!pLoadedManifest || pLoadedManifest->id() != GraphicEQEffect::getId()) {
        const EffectManifestPointer pGraphicEq = m_pBackendManager->getManifest(
                GraphicEQEffect::getId(), EffectBackendType::BuiltIn);
        VERIFY_OR_DEBUG_ASSERT(pGraphicEq) {
            return;
        }
        pOutputSlot->loadEffectWithDefaults(pGraphicEq);
    }

    // The Levels page's band gains survive a power-off. They predate the
    // effects.xml autosave below, when that file was only written on a clean
    // shutdown, so each band also goes to mixxx.cfg (crash-safe autosave) the
    // moment it changes, and that copy wins over effects.xml here. Set through a proxy
    // so the parameter slot hears it, as it would a knob.
    const unsigned int numBands = pOutputSlot->numParameters(EffectParameterType::Knob);
    for (unsigned int band = 1; band <= numBands; ++band) {
        const ConfigKey bandKey(pOutputSlot->getGroup(),
                QStringLiteral("parameter") + QString::number(band));
        const ConfigKey storedKey(QStringLiteral("[BiteDJ]"),
                QStringLiteral("master_eq_") + QString::number(band));
        auto pBand = std::make_unique<ControlProxy>(bandKey);
        if (!pBand->valid()) {
            continue;
        }
        if (m_pConfig->exists(storedKey)) {
            pBand->set(m_pConfig->getValue(storedKey, pBand->get()));
        }
        UserSettingsPointer pConfig = m_pConfig;
        pBand->connectValueChanged(pBand.get(), [pConfig, storedKey](double value) {
            pConfig->setValue(storedKey, value);
        });
        m_masterEqBands.push_back(std::move(pBand));
    }

    // Bite DJ: from here on effects.xml follows the live state (see
    // kEffectsXmlAutoSaveIntervalMs). Not any earlier: until readEffectsXml()
    // has run, the live state is the defaults, and saving it would replace
    // the DJ's file with them. The baseline is what was just loaded, so a boot
    // that changes nothing writes nothing.
    m_savedEffectsXml = effectsXml();
    m_effectsXmlAutoSaveTimer.setInterval(kEffectsXmlAutoSaveIntervalMs);
    m_effectsXmlAutoSaveTimer.callOnTimeout([this] {
        saveEffectsXml();
    });
    m_effectsXmlAutoSaveTimer.start();
    qDebug().nospace() << "EffectsManager: effects.xml autosave armed: checked every "
                       << kEffectsXmlAutoSaveIntervalMs << " ms, written only when it differs from the "
                       << m_savedEffectsXml.size() << "-byte state just loaded";
}

void EffectsManager::registerInputChannel(const ChannelHandleAndGroup& handle_group) {
    VERIFY_OR_DEBUG_ASSERT(!m_registeredInputChannels.contains(handle_group)) {
        return;
    }
    m_registeredInputChannels.insert(handle_group);

    // EqualizerEffectChains, QuickEffectChains, and OutputEffectChains
    // only process one input channel, so they do not need to have new input
    // channels registered.
    for (EffectChainPointer pChainSlot : std::as_const(m_standardEffectChains)) {
        pChainSlot->registerInputChannel(handle_group);
    }
}

void EffectsManager::registerOutputChannel(const ChannelHandleAndGroup& handle_group) {
    VERIFY_OR_DEBUG_ASSERT(!m_registeredOutputChannels.contains(handle_group)) {
        return;
    }
    m_registeredOutputChannels.insert(handle_group);
}

void EffectsManager::addStandardEffectChains() {
    for (int i = 0; i < kNumStandardEffectUnits; ++i) {
        VERIFY_OR_DEBUG_ASSERT(!m_effectChainSlotsByGroup.contains(
                StandardEffectChain::formatEffectChainGroup(i))) {
            continue;
        }

        auto pChainSlot = StandardEffectChainPointer(
                new StandardEffectChain(i, this, m_pMessenger));

        m_standardEffectChains.append(pChainSlot);
        m_effectChainSlotsByGroup.insert(pChainSlot->group(), pChainSlot);
    }
}

void EffectsManager::addOutputEffectChain() {
    m_outputEffectChain = OutputEffectChainPointer(
            new OutputEffectChain(this, m_pMessenger));
    m_effectChainSlotsByGroup.insert(m_outputEffectChain->group(), m_outputEffectChain);
}

EffectChainPointer EffectsManager::getOutputEffectChain() const {
    return m_outputEffectChain;
}

EffectChainPointer EffectsManager::getStandardEffectChain(int unitNumber) const {
    VERIFY_OR_DEBUG_ASSERT(0 <= unitNumber && unitNumber < m_standardEffectChains.size()) {
        return EffectChainPointer();
    }
    return m_standardEffectChains.at(unitNumber);
}

void EffectsManager::addDeck(const ChannelHandleAndGroup& deckHandleGroup) {
    addEqualizerEffectChain(deckHandleGroup);
    addQuickEffectChain(deckHandleGroup);
    // If a deck is added after setup() was run we need to read effects.xml
    // again to initialize its QuickEffect chain, either with defaults or the
    // previous state.
    if (m_initializedFromEffectsXml) {
        readEffectsXmlSingleDeck(deckHandleGroup.m_name);
        if (m_pSmartCfx) {
            m_pSmartCfx->deckAdded(deckHandleGroup.m_name);
        }
        // What was just loaded for the deck is already in the file.
        if (m_effectsXmlAutoSaveTimer.isActive()) {
            m_savedEffectsXml = effectsXml();
        }
    }
}

void EffectsManager::addEqualizerEffectChain(const ChannelHandleAndGroup& deckHandleGroup) {
    VERIFY_OR_DEBUG_ASSERT(!m_equalizerEffectChains.contains(
            EqualizerEffectChain::formatEffectChainGroup(deckHandleGroup.name()))) {
        return;
    }

    auto pChainSlot = EqualizerEffectChainPointer(
            new EqualizerEffectChain(deckHandleGroup, this, m_pMessenger));

    m_equalizerEffectChains.insert(deckHandleGroup.name(), pChainSlot);
    m_effectChainSlotsByGroup.insert(pChainSlot->group(), pChainSlot);
}

void EffectsManager::addQuickEffectChain(const ChannelHandleAndGroup& deckHandleGroup) {
    VERIFY_OR_DEBUG_ASSERT(!m_quickEffectChains.contains(
            QuickEffectChain::formatEffectChainGroup(deckHandleGroup.name()))) {
        return;
    }

    auto pChainSlot = QuickEffectChainPointer(
            new QuickEffectChain(deckHandleGroup, this, m_pMessenger));

    m_quickEffectChains.insert(deckHandleGroup.name(), pChainSlot);
    m_effectChainSlotsByGroup.insert(pChainSlot->group(), pChainSlot);
}

void EffectsManager::loadDefaultEqsAndQuickEffects() {
    auto pDefaultEqEffect = m_pChainPresetManager->getDefaultEqEffect();
    for (const auto& pEqChainSlot : std::as_const(m_equalizerEffectChains)) {
        const auto pEqEffectSlot = pEqChainSlot->getEffectSlot(0);
        VERIFY_OR_DEBUG_ASSERT(pEqEffectSlot) {
            return;
        }
        pEqEffectSlot->loadEffectWithDefaults(pDefaultEqEffect);
    }

    const auto pDefaultQuickEffectPreset =
            m_pChainPresetManager->getDefaultQuickEffectPreset();
    for (const auto& pChainSlot : std::as_const(m_quickEffectChains)) {
        pChainSlot->loadChainPreset(pDefaultQuickEffectPreset);
    }
}

EffectChainPointer EffectsManager::getEffectChain(
        const QString& group) const {
    return m_effectChainSlotsByGroup.value(group);
}

bool EffectsManager::isAdoptMetaknobSettingEnabled() const {
    return m_pConfig->getValue(ConfigKey("[Effects]", "AdoptMetaknobValue"), true);
}

void EffectsManager::readEffectsXml() {
    QDir settingsPath(m_pConfig->getSettingsPath());
    QFile file(settingsPath.absoluteFilePath(kEffectsXmlFile));
    QDomDocument doc;

    if (file.open(QIODevice::ReadOnly)) {
        doc.setContent(&file);
    }
    file.close();

    // Note: QuickEffect and EQ chains are created only for existing main decks,
    // thus only for those the configured presets are requested
    const QStringList deckStrings = m_quickEffectChains.keys();
    EffectsXmlData data = m_pChainPresetManager->readEffectsXml(doc, deckStrings);

    for (int i = 0; i < data.standardEffectChainPresets.size(); i++) {
        m_standardEffectChains.value(i)->loadChainPreset(data.standardEffectChainPresets.at(i));
    }

    if (!data.outputChainPreset.isNull()) {
        m_outputEffectChain->loadChainPreset(data.outputChainPreset);
    }

    QHashIterator<QString, EffectManifestPointer> eqIt(data.eqEffectManifests);
    while (eqIt.hasNext()) {
        eqIt.next();
        auto pChainSlot = m_equalizerEffectChains.value(eqIt.key());
        if (pChainSlot) {
            const auto pEffectSlot = pChainSlot->getEffectSlot(0);
            VERIFY_OR_DEBUG_ASSERT(pEffectSlot) {
                return;
            }
            pEffectSlot->loadEffectWithDefaults(eqIt.value());
        }
    }

    QHashIterator<QString, EffectChainPresetPointer> qeDataIt(data.quickEffectChainPresets);
    while (qeDataIt.hasNext()) {
        qeDataIt.next();
        auto pChainSlot = m_quickEffectChains.value(qeDataIt.key());
        if (pChainSlot) {
            pChainSlot->loadChainPreset(qeDataIt.value());
        }
    }

    m_pVisibleEffectsList->readEffectsXml(doc, m_pBackendManager);
}

void EffectsManager::readEffectsXmlSingleDeck(const QString& deckGroup) {
    QDir settingsPath(m_pConfig->getSettingsPath());
    QFile file(settingsPath.absoluteFilePath(kEffectsXmlFile));
    QDomDocument doc;

    if (file.open(QIODevice::ReadOnly)) {
        doc.setContent(&file);
    }
    file.close();

    EffectXmlDataSingleDeck data =
            m_pChainPresetManager->readEffectsXmlSingleDeck(doc, deckGroup);

    // Load EQ effect
    auto pEqChainSlot = m_equalizerEffectChains.value(deckGroup);
    if (pEqChainSlot) {
        const auto pEffectSlot = pEqChainSlot->getEffectSlot(0);
        VERIFY_OR_DEBUG_ASSERT(pEffectSlot) {
            return;
        }
        pEffectSlot->loadEffectWithDefaults(data.eqEffectManifest);
    }

    // Load Quick Effect
    auto pQuickEffectChainSlot = m_quickEffectChains.value(deckGroup);
    if (pQuickEffectChainSlot) {
        pQuickEffectChainSlot->loadChainPreset(data.quickEffectChainPreset);
    }
}

void EffectsManager::saveEffectsXml() {
    const QByteArray xml = effectsXml();
    // Empty only when the state could not be read out, which must never
    // replace the DJ's file.
    if (xml.isEmpty() || xml == m_savedEffectsXml) {
        ++m_effectsXmlUnchangedChecks;
        return;
    }
    QElapsedTimer writeTimer;
    writeTimer.start();
    if (!writeEffectsXml(xml)) {
        return;
    }
    // Bite DJ: one line per write at --log-level debug: how often effects.xml
    // really reaches the card, and how many checks in between found it already
    // up to date.
    if (mixxx::Logging::enabled(mixxx::LogLevel::Debug)) {
        qDebug().nospace() << "EffectsManager: wrote effects.xml, " << xml.size()
                           << " bytes, written+fsynced in " << writeTimer.elapsed()
                           << " ms; "
                           << (m_sinceEffectsXmlWrite.isValid()
                                              ? QString::number(m_sinceEffectsXmlWrite.elapsed()) +
                                                      QStringLiteral(" ms after the previous write")
                                              : QStringLiteral("first write this session"))
                           << ", " << m_effectsXmlUnchangedChecks
                           << " check(s) in between found nothing to write";
    }
    m_savedEffectsXml = xml;
    m_effectsXmlUnchangedChecks = 0;
    m_sinceEffectsXmlWrite.start();
}

QByteArray EffectsManager::effectsXml() {
    QDomDocument doc(EffectXml::kRoot);
    doc.setContent(EffectXml::kFileHeader);
    QDomElement rootElement = doc.createElement(EffectXml::kRoot);
    rootElement.setAttribute(
            "schemaVersion", QString::number(EffectXml::kXmlSchemaVersion));
    doc.appendChild(rootElement);

    QHash<QString, EffectManifestPointer> eqEffectManifests;
    eqEffectManifests.reserve(m_equalizerEffectChains.size());
    QHashIterator<QString, EqualizerEffectChainPointer> eqIt(m_equalizerEffectChains);
    while (eqIt.hasNext()) {
        eqIt.next();
        const auto pEffectSlot = eqIt.value()->getEffectSlot(0);
        VERIFY_OR_DEBUG_ASSERT(pEffectSlot) {
            return QByteArray();
        }
        auto pManifest = pEffectSlot->getManifest();
        eqEffectManifests.insert(eqIt.key(), pManifest);
    }

    QHash<QString, EffectChainPresetPointer> quickEffectChainPresets;
    quickEffectChainPresets.reserve(m_quickEffectChains.size());
    QHashIterator<QString, QuickEffectChainPointer> qeIt(m_quickEffectChains);
    while (qeIt.hasNext()) {
        qeIt.next();
        auto* pQuickEffectChain = qeIt.value().data();
        // Bite DJ: while Smart CFX holds the knob, the deck's own chain is
        // what it comes back to, so that is what is kept.
        auto pPreset = m_pSmartCfx ? m_pSmartCfx->chainToSave(qeIt.key()) : nullptr;
        if (!pPreset) {
            pPreset = EffectChainPresetPointer::create(pQuickEffectChain);
        }
        quickEffectChainPresets.insert(qeIt.key(), pPreset);
    }

    QList<EffectChainPresetPointer> standardEffectChainPresets;
    standardEffectChainPresets.reserve(m_quickEffectChains.size());
    for (const auto& pChainSlot : std::as_const(m_standardEffectChains)) {
        auto* pChain = pChainSlot.data();
        auto pPreset = EffectChainPresetPointer::create(pChain);
        standardEffectChainPresets.append(pPreset);
    }

    const auto outputChainPreset = m_outputEffectChain.isNull()
            // required for tests when no output effect chain exists
            ? EffectChainPresetPointer::create()
            // no ownership concerns apply because we're just calling
            // EffectChainPreset::EffectChainPreset(const EffectChain* chain)
            : EffectChainPresetPointer::create(m_outputEffectChain.data());

    m_pChainPresetManager->saveEffectsXml(&doc,
            EffectsXmlData{
                    eqEffectManifests,
                    quickEffectChainPresets,
                    standardEffectChainPresets,
                    outputChainPreset});

    m_pVisibleEffectsList->saveEffectsXml(&doc, m_pBackendManager);

    return doc.toString().toUtf8();
}

// Bite DJ: replace effects.xml atomically and durably. The stock code
// truncated the file in place, so a power cut during a save (which, with the
// autosave, is any time) could leave it empty: every effect back to defaults.
// Now a reader sees the whole old file or the whole new one, and the new one
// is on the card before the rename publishes it (see ConfigObject::save()).
bool EffectsManager::writeEffectsXml(const QByteArray& xml) {
    QDir settingsPath(m_pConfig->getSettingsPath());
    if (!settingsPath.exists()) {
        return false;
    }
    QSaveFile file(settingsPath.absoluteFilePath(kEffectsXmlFile));
    if (!file.open(QIODevice::WriteOnly)) {
        qWarning() << "EffectsManager: could not save effects.xml file";
        return false;
    }
    if (file.write(xml) != xml.size() || !file.flush() || ::fsync(file.handle()) != 0) {
        qWarning() << "EffectsManager: could not write effects.xml file";
        file.cancelWriting();
        return false;
    }
    if (!file.commit()) {
        qWarning() << "EffectsManager: could not replace effects.xml file:"
                   << file.errorString();
        return false;
    }
    const int dirFd = ::open(QFile::encodeName(settingsPath.absolutePath()).constData(),
            O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (dirFd >= 0) {
        ::fsync(dirFd);
        ::close(dirFd);
    }
    return true;
}

#include "effects/smartcfx.h"

#include <QDomDocument>
#include <QFile>

#include "control/controlobject.h"
#include "control/controlpushbutton.h"
#include "effects/chains/quickeffectchain.h"
#include "effects/effectsmanager.h"
#include "effects/presets/effectchainpreset.h"
#include "moc_smartcfx.cpp"

const QString SmartCfx::kGroup = QStringLiteral("[SmartCFX]");

namespace {
const QString kPresetDirectory = QStringLiteral("/effects/smartcfx/");

EffectChainPresetPointer readPreset(const QString& filePath) {
    QFile file(filePath);
    if (!file.open(QIODevice::ReadOnly)) {
        qWarning() << "Smart CFX: could not open preset" << filePath;
        return nullptr;
    }
    QDomDocument doc;
    if (!doc.setContent(&file)) {
        qWarning() << "Smart CFX: could not read XML from preset" << filePath;
        return nullptr;
    }
    auto pPreset = EffectChainPresetPointer::create(doc.documentElement());
    if (pPreset->isEmpty()) {
        qWarning() << "Smart CFX: preset has no effects" << filePath;
        return nullptr;
    }
    // Not a chain preset of the DJ's: never saved or edited as one.
    pPreset->setReadOnly();
    return pPreset;
}
} // anonymous namespace

// static
const QStringList& SmartCfx::presetNames() {
    // rekordbox's Smart CFX less Reflect Echo, which needs a reverse echo
    // Bite DJ does not have. The files are "<n> <name>.xml", n from 1.
    static const QStringList kNames = {
            QStringLiteral("Phantom Echo"),
            QStringLiteral("Mobius Echo"),
            QStringLiteral("Vaporize"),
            QStringLiteral("Noise Chopper"),
            QStringLiteral("Cyberjet"),
            QStringLiteral("Cyberpitch"),
            QStringLiteral("Twister"),
    };
    return kNames;
}

SmartCfx::SmartCfx(UserSettingsPointer pConfig, EffectsManager* pEffectsManager)
        : m_pConfig(pConfig),
          m_pEffectsManager(pEffectsManager),
          m_enabled(false),
          m_preset(0) {
    const QString directory = m_pConfig->getResourcePath() + kPresetDirectory;
    const QStringList& names = presetNames();
    for (int i = 0; i < names.size(); ++i) {
        auto pPreset = readPreset(directory +
                QString::number(i + 1) + QChar(' ') + names.at(i) +
                QStringLiteral(".xml"));
        if (pPreset) {
            m_presets.append(pPreset);
        }
    }

    m_pNumPresets = std::make_unique<ControlObject>(
            ConfigKey(kGroup, QStringLiteral("num_presets")));
    m_pNumPresets->setReadOnly();
    m_pNumPresets->forceSet(m_presets.size());

    m_pEnabled = std::make_unique<ControlPushButton>(
            ConfigKey(kGroup, QStringLiteral("enabled")));
    m_pEnabled->setButtonMode(ControlPushButton::TOGGLE);
    m_pEnabled->connectValueChangeRequest(m_pEnabled.get(),
            [this](double value) { setEnabled(value > 0.0); });

    const ConfigKey presetKey(kGroup, QStringLiteral("preset"));
    m_pPreset = std::make_unique<ControlPushButton>(presetKey);
    m_pPreset->setButtonMode(ControlPushButton::TOGGLE);
    m_pPreset->setStates(std::max(1, static_cast<int>(m_presets.size())));
    m_preset = std::clamp(m_pConfig->getValue(presetKey, 0),
            0,
            std::max(0, static_cast<int>(m_presets.size()) - 1));
    m_pPreset->setAndConfirm(m_preset);
    m_pPreset->connectValueChangeRequest(m_pPreset.get(),
            [this](double value) { setPreset(static_cast<int>(std::lround(value))); });

    m_pNextPreset = std::make_unique<ControlPushButton>(
            ConfigKey(kGroup, QStringLiteral("next_preset")));
    connect(m_pNextPreset.get(),
            &ControlObject::valueChanged,
            this,
            [this](double value) {
                if (value > 0.0) {
                    stepPreset(1);
                }
            });
    m_pPrevPreset = std::make_unique<ControlPushButton>(
            ConfigKey(kGroup, QStringLiteral("prev_preset")));
    connect(m_pPrevPreset.get(),
            &ControlObject::valueChanged,
            this,
            [this](double value) {
                if (value > 0.0) {
                    stepPreset(-1);
                }
            });
}

SmartCfx::~SmartCfx() = default;

bool SmartCfx::isEnabled() const {
    return m_enabled;
}

int SmartCfx::presetIndex() const {
    return m_preset;
}

int SmartCfx::numPresets() const {
    return static_cast<int>(m_presets.size());
}

EffectChainPresetPointer SmartCfx::presetAt(int index) const {
    return m_presets.value(index);
}

EffectChainPresetPointer SmartCfx::chainToSave(const QString& deckGroup) const {
    return m_ownChains.value(deckGroup);
}

void SmartCfx::deckAdded(const QString& deckGroup) {
    if (m_enabled) {
        apply(deckGroup);
    }
}

void SmartCfx::setEnabled(bool enabled) {
    if (enabled && m_presets.isEmpty()) {
        // Nothing to play: stay off rather than leave the knob silent.
        enabled = false;
    }
    m_pEnabled->setAndConfirm(enabled ? 1.0 : 0.0);
    if (enabled == m_enabled) {
        return;
    }
    m_enabled = enabled;
    const auto& chains = m_pEffectsManager->quickEffectChains();
    for (auto it = chains.constBegin(); it != chains.constEnd(); ++it) {
        if (enabled) {
            apply(it.key());
        } else {
            restore(it.key());
        }
    }
}

void SmartCfx::setPreset(int index) {
    if (m_presets.isEmpty()) {
        return;
    }
    index = std::clamp(index, 0, static_cast<int>(m_presets.size()) - 1);
    m_pPreset->setAndConfirm(index);
    if (index == m_preset) {
        return;
    }
    m_preset = index;
    m_pConfig->setValue(m_pPreset->getKey(), index);
    if (m_enabled) {
        const auto& chains = m_pEffectsManager->quickEffectChains();
        for (auto it = chains.constBegin(); it != chains.constEnd(); ++it) {
            apply(it.key());
        }
    }
}

void SmartCfx::stepPreset(int direction) {
    const int count = static_cast<int>(m_presets.size());
    if (count == 0) {
        return;
    }
    setPreset((((m_preset + direction) % count) + count) % count);
}

void SmartCfx::apply(const QString& deckGroup) {
    auto pChain = m_pEffectsManager->getQuickEffectChain(deckGroup);
    auto pPreset = m_presets.value(m_preset);
    if (!pChain || !pPreset) {
        return;
    }
    if (!m_ownChains.contains(deckGroup)) {
        m_ownChains.insert(deckGroup,
                EffectChainPresetPointer::create(pChain.data()));
    }
    // Loading a preset moves the super knob to the preset's; keep it where
    // the hardware knob is, so nothing jumps until the DJ turns it.
    const double super = pChain->getSuperParameter();
    pChain->loadChainPreset(pPreset);
    pChain->setSuperParameter(super, true);
}

void SmartCfx::restore(const QString& deckGroup) {
    auto pChain = m_pEffectsManager->getQuickEffectChain(deckGroup);
    auto pOwnChain = m_ownChains.take(deckGroup);
    if (!pChain || !pOwnChain) {
        return;
    }
    const double super = pChain->getSuperParameter();
    pChain->loadChainPreset(pOwnChain);
    pChain->setSuperParameter(super, true);
}

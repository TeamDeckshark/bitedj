#pragma once

#include <QHash>
#include <QObject>
#include <QString>
#include <QStringList>
#include <memory>

#include "effects/defs.h"
#include "preferences/usersettings.h"

class ControlObject;
class ControlPushButton;
class EffectsManager;

/// Bite DJ: Smart CFX, after rekordbox's. One switch for every deck turns
/// the deck's CFX (filter) knob from the deck's own CFX (Filter, Crush or
/// Sweep) to the Smart CFX preset picked for all decks. The knob is quiet at
/// its centre detent and plays the preset toward either stop.
///
/// Controls, all under [SmartCFX]:
///   enabled      toggle, Smart CFX on or off; off at every launch
///   preset       0 .. num_presets - 1, the preset for every deck; kept in
///                mixxx.cfg
///   next_preset, prev_preset   push buttons that step preset, wrapping
///   num_presets  read only
///
/// Switching on keeps each deck's QuickEffect chain as it was and loads the
/// preset in its place; switching off loads the kept chain back, so a deck's
/// CFX mode comes back as the DJ left it. The super knob stays where the
/// hardware knob is through both. effects.xml is written with the kept chain,
/// so a power cut with Smart CFX on does not leave a preset on the knob.
///
/// The presets are read from res/effects/smartcfx, not the chain preset
/// list: they belong to this switch and do not show up as QuickEffect
/// presets. Their order is presetNames(), which the skin's labels follow.
class SmartCfx : public QObject {
    Q_OBJECT
  public:
    static const QString kGroup;
    static const QStringList& presetNames();

    SmartCfx(UserSettingsPointer pConfig, EffectsManager* pEffectsManager);
    ~SmartCfx() override;

    bool isEnabled() const;
    int presetIndex() const;
    int numPresets() const;
    /// Null for a preset whose file did not load.
    EffectChainPresetPointer presetAt(int index) const;

    /// The chain for effects.xml for a deck: its own while Smart CFX is on.
    EffectChainPresetPointer chainToSave(const QString& deckGroup) const;

    /// Called for a deck added after construction, once its QuickEffect
    /// chain has its own preset, so it joins in while Smart CFX is on.
    void deckAdded(const QString& deckGroup);

  private:
    bool hasAnyPreset() const;
    void setEnabled(bool enabled);
    void setPreset(int index);
    void stepPreset(int direction);
    void apply(const QString& deckGroup);
    void restore(const QString& deckGroup);

    UserSettingsPointer m_pConfig;
    EffectsManager* m_pEffectsManager;
    QList<EffectChainPresetPointer> m_presets;
    // A deck's own chain, kept while Smart CFX is on.
    QHash<QString, EffectChainPresetPointer> m_ownChains;
    bool m_enabled;
    int m_preset;

    std::unique_ptr<ControlPushButton> m_pEnabled;
    std::unique_ptr<ControlPushButton> m_pPreset;
    std::unique_ptr<ControlPushButton> m_pNextPreset;
    std::unique_ptr<ControlPushButton> m_pPrevPreset;
    std::unique_ptr<ControlObject> m_pNumPresets;
};

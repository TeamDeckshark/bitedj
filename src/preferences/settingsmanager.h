#pragma once

#include <QElapsedTimer>
#include <QObject>
#include <QTimer>

#ifdef __BROADCAST__
#include "preferences/broadcastsettings.h"
#endif
#include "preferences/usersettings.h"

class SettingsManager : public QObject {
    Q_OBJECT
  public:
    explicit SettingsManager(const QString& settingsPath);
    ~SettingsManager() override;

    UserSettingsPointer settings() const {
        return m_pSettings;
    }

#ifdef __BROADCAST__
    BroadcastSettingsPointer broadcastSettings() const {
        return m_pBroadcastSettings;
    }
#endif

    void save();

    /// Bite DJ: at --log-level debug, log the autosave policy and what the
    /// startup parse left out of the settings. Called once logging is up,
    /// which is after mixxx.cfg has been read.
    void logDebugState() const;

    bool shouldRescanLibrary() {
        return m_bShouldRescanLibrary;
    }

  private slots:
    void slotSettingsDirty();

  private:
    UserSettingsPointer m_pSettings;
    // Bite DJ: flush dirty settings to disk shortly after every change.
    // The appliance is hard-powered-off, so the stock save-on-clean-exit
    // never runs; single-shot (not restarted while pending) so a burst of
    // changes coalesces into one write with bounded latency. Saves are also
    // spaced at least kAutoSaveMinIntervalMs apart (see slotSettingsDirty),
    // which is what bounds a continuous stream of changes.
    QTimer m_autoSaveTimer;
    // Since the last save; invalid until the first one.
    QElapsedTimer m_sinceLastSave;
    // Since the first change the pending autosave is for (debug log only).
    QElapsedTimer m_sinceFirstUnsavedChange;
    bool m_bShouldRescanLibrary;
#ifdef __BROADCAST__
    BroadcastSettingsPointer m_pBroadcastSettings;
#endif
};

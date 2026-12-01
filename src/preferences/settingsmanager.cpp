#include "preferences/settingsmanager.h"

#include <QDir>

#include "control/control.h"
#include "moc_settingsmanager.cpp"
#include "preferences/upgrade.h"
#include "util/assert.h"
#include "util/logging.h"

#include <algorithm>

namespace {
constexpr int kAutoSaveDelayMs = 1000;
// Bite DJ: no two autosaves closer than this. Each one rewrites mixxx.cfg and
// fsyncs it and its directory, i.e. two journal commits and a cache flush on
// the SD card. Settings that are turned rather than toggled (the Levels page's
// gains and EQ bands, any persistent control: ControlDoublePrivate::setInner
// writes those through on every change) used to cost a save every second for
// as long as the knob moved. A change after a quiet spell is still on the card
// a second later; only changes that follow a save within this window wait for
// the rest of it. Session state never gets this far: it is not saved at all
// (isSessionOnlyConfigKey).
constexpr qint64 kAutoSaveMinIntervalMs = 5000;
} // namespace

SettingsManager::SettingsManager(const QString& settingsPath)
        : m_bShouldRescanLibrary(false) {
    // First make sure the settings path exists. If we don't then other parts of
    // Mixxx (such as the library) will produce confusing errors.
    if (!QDir(settingsPath).exists()) {
        QDir().mkpath(settingsPath);
    }

    // Check to see if this is the first time this version of Mixxx is run
    // after an upgrade and make any needed changes.
    Upgrade upgrader;
    m_pSettings = upgrader.versionUpgrade(settingsPath);
    VERIFY_OR_DEBUG_ASSERT(!m_pSettings.isNull()) {
        m_pSettings = UserSettingsPointer(new UserSettings(""));
    }
    m_bShouldRescanLibrary = upgrader.rescanLibrary();

    ControlDoublePrivate::setUserConfig(m_pSettings);

    m_autoSaveTimer.setSingleShot(true);
    m_autoSaveTimer.setInterval(kAutoSaveDelayMs);
    connect(&m_autoSaveTimer,
            &QTimer::timeout,
            this,
            [this] {
                save();
            });
    // The dirty callback fires from whichever thread changed the config
    // (GUI, controller, ...); hop to this object's thread before touching
    // the timer.
    m_pSettings->setDirtyCallback([this] {
        QMetaObject::invokeMethod(
                this,
                [this] {
                    slotSettingsDirty();
                },
                Qt::QueuedConnection);
    });

#ifdef __BROADCAST__
    m_pBroadcastSettings = BroadcastSettingsPointer(
                               new BroadcastSettings(m_pSettings));
#endif
}

SettingsManager::~SettingsManager() {
    // The callback captures this; drop it before we go away. Takes the
    // config's write lock, so no thread is mid-invocation afterwards.
    m_pSettings->setDirtyCallback(nullptr);
    ControlDoublePrivate::setUserConfig(UserSettingsPointer());
}

void SettingsManager::slotSettingsDirty() {
    if (m_autoSaveTimer.isActive()) {
        return;
    }
    qint64 delayMs = kAutoSaveDelayMs;
    if (m_sinceLastSave.isValid()) {
        delayMs = std::max(delayMs, kAutoSaveMinIntervalMs - m_sinceLastSave.elapsed());
    }
    m_sinceFirstUnsavedChange.start();
    m_autoSaveTimer.start(static_cast<int>(delayMs));
}

void SettingsManager::save() {
    m_pSettings->save();
    // Bite DJ: the spacing the SD card actually sees. ConfigObject::save()
    // logs what the write carried; this says when, and how long the first
    // change in it waited.
    if (mixxx::Logging::enabled(mixxx::LogLevel::Debug)) {
        qDebug().nospace() << "SettingsManager: mixxx.cfg autosave "
                           << (m_sinceLastSave.isValid()
                                              ? QString::number(m_sinceLastSave.elapsed()) +
                                                      QStringLiteral(" ms after the previous one")
                                              : QStringLiteral("(first this session)"))
                           << ", first change waited "
                           << (m_sinceFirstUnsavedChange.isValid()
                                              ? m_sinceFirstUnsavedChange.elapsed()
                                              : -1)
                           << " ms (policy: " << kAutoSaveDelayMs << " ms after a change, "
                           << kAutoSaveMinIntervalMs << " ms apart)";
    }
    m_sinceFirstUnsavedChange.invalidate();
    m_sinceLastSave.start();
}

void SettingsManager::logDebugState() const {
    const QStringList ignored = m_pSettings->sessionOnlyIgnoredOnParse();
    qDebug().noquote().nospace()
            << "SettingsManager: mixxx.cfg autosaves " << kAutoSaveDelayMs
            << " ms after a change, at most once per " << kAutoSaveMinIntervalMs
            << " ms; session-only keys are never written. Startup parse ignored "
            << ignored.size() << " session-only line(s)"
            << (ignored.isEmpty() ? QString() : QStringLiteral(": ") + ignored.join(QLatin1Char(' ')));
}

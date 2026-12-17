#include "mixxxmainwindow.h"

#include <QAbstractItemView>
#include <QCloseEvent>
#include <QDebug>
#include <QFile>
#include <QFileDialog>
#include <QKeyEvent>
#include <QOpenGLContext>
#include <QPlainTextEdit>
#include <QPointer>
#include <QTextEdit>
#include <QUrl>

#ifdef __LINUX__
#include <signal.h>

#include <QDBusConnection>
#include <QDBusConnectionInterface>
#endif

#ifdef MIXXX_USE_QOPENGL
#include "widget/tooltipqopengl.h"
#include "widget/winitialglwidget.h"
#endif

#include "controllers/keyboard/keyboardeventfilter.h"
#include "coreservices.h"
#include "defs_urls.h"
#include "dialog/dlgabout.h"
#include "dialog/dlgdevelopertools.h"
#include "dialog/dlgkeywheel.h"
#include "moc_mixxxmainwindow.cpp"
#include "preferences/dialog/dlgpreferences.h"
#ifdef __BROADCAST__
#include "broadcast/broadcastmanager.h"
#endif
#include "control/controlindicatortimer.h"
#include "library/library.h"
#include "library/library_prefs.h"
#ifdef __ENGINEPRIME__
#include "library/export/libraryexporter.h"
#endif
#include "library/trackcollectionmanager.h"
#include "mixer/playerinfo.h"
#include "mixer/playermanager.h"
#include "notifications/notifications.h"
#include "recording/recordingmanager.h"
#include "skin/characterpriority.h"
#include "skin/highcontrast.h"
#include "skin/legacy/launchimage.h"
#include "skin/skinloader.h"
#include "skin/skintheme.h"
#include "skin/waveformorientation.h"
#include "soundio/soundmanager.h"
#include "sources/soundsourceproxy.h"
#include "track/track.h"
#include "util/debug.h"
#include "util/desktophelper.h"
#include "util/sandbox.h"
#include "util/scopedoverridecursor.h"
#include "util/timer.h"
#include "util/versionstore.h"
#include "waveform/guitick.h"
#include "waveform/sharedglcontext.h"
#include "waveform/visualsmanager.h"
#include "waveform/waveformwidgetfactory.h"
#include "widget/wglwidget.h"
#include "widget/wmainmenubar.h"

#ifdef __VINYLCONTROL__
#include "vinylcontrol/vinylcontrolmanager.h"
#endif

namespace {
#ifdef __LINUX__
// Detect if the desktop supports a global menu to decide whether we need to rebuild
// and reconnect the menu bar when switching to/from fullscreen mode.
// Compared to QMenuBar::isNativeMenuBar() (requires a set menu bar) and
// Qt::AA_DontUseNativeMenuBar, which may both change, this is way more reliable
// since it's rather unlikely that the Appmenu.Registrar service is unloaded/stopped
// while Mixxx is running.
// This is a reimplementation of QGenericUnixTheme > checkDBusGlobalMenuAvailable()
inline bool supportsGlobalMenu() {
#ifndef QT_NO_DBUS
    QDBusConnection conn = QDBusConnection::sessionBus();
    if (const auto* pIface = conn.interface()) {
        return pIface->isServiceRegistered("com.canonical.AppMenu.Registrar");
    }
#endif
    return false;
}
#endif

const ConfigKey kHideMenuBarConfigKey = ConfigKey("[Config]", "hide_menubar");

// Bite DJ: how long a setting that can only be applied by rebuilding the skin
// waits first, so its sticky message paints before the GUI thread goes away for
// the duration of the rebuild. Same value as the audio Apply's delay.
constexpr int kSkinRebootPaintDelayMs = 300;

// Bite DJ: how long character priority waits for the taps to stop before it
// spends a skin rebuild. The control is a five-state cycle button, so walking
// AUTO -> KR emits four changes in as many taps; without this the DJ would be
// locked out by the busy flag after the first one and have to wait out a
// rebuild between each of the rest. Comfortably longer than a deliberate
// double-tap, short enough that the change still feels like it lands on its
// own. The button's own label updates on every tap, so the wait is never
// silent.
constexpr int kCharacterPriorityDebounceMs = 700;

// Bite DJ: a widget that takes typed text, and so wants the on-screen keyboard.
// Item views are excluded: QAbstractItemView sets Qt::WA_InputMethodEnabled
// for keyboard search and editable cells, but a cell editor is a QLineEdit with
// focus of its own, which counts.
bool isTextEntryWidget(const QWidget* pWidget) {
    return pWidget && pWidget->testAttribute(Qt::WA_InputMethodEnabled) &&
            !qobject_cast<const QAbstractItemView*>(pWidget);
}

#ifdef __LINUX__
// the on-screen keyboard. It forwards the request to wvkbd and remembers it
// across wvkbd restarts. Mixxx has to drive this itself: Qt 6.8's
// zwp_text_input_v3 backend enables text input when the window gains keyboard
// focus and disables it only when the window loses it (its
// enableSurface()/disableSurface() are empty), so the compositor never hears
// about focus moving between widgets, and an input method can't tell a text
// field from a fader. The supervisor writes its pid under XDG_RUNTIME_DIR,
// which sway passes to both of them. Without the file (no OSK, or not the
// kiosk) this does nothing.
void requestOnScreenKeyboard(bool show) {
    const QByteArray runtimeDir = qgetenv("XDG_RUNTIME_DIR");
    if (runtimeDir.isEmpty()) {
        return;
    }
    QFile pidFile(QString::fromLocal8Bit(runtimeDir) +
            QStringLiteral("/osk-supervisor.pid"));
    if (!pidFile.open(QIODevice::ReadOnly)) {
        return;
    }
    bool ok = false;
    const int pid = pidFile.readAll().trimmed().toInt(&ok);
    if (ok && pid > 1) {
        kill(static_cast<pid_t>(pid), show ? SIGUSR2 : SIGUSR1);
    }
}
#endif
} // namespace

MixxxMainWindow::MixxxMainWindow(std::shared_ptr<mixxx::CoreServices> pCoreServices)
        : m_pCoreServices(pCoreServices),
          m_pCentralWidget(nullptr),
          m_pLaunchImage(nullptr),
#ifndef __APPLE__
          m_prevState(Qt::WindowNoState),
#endif
          m_noVinylInputDialog(nullptr),
          m_noPassthroughInputDialog(nullptr),
          m_noMicInputDialog(nullptr),
          m_noAuxInputDialog(nullptr),
          m_pGuiTick(nullptr),
#ifdef __LINUX__
          m_supportsGlobalMenuBar(supportsGlobalMenu()),
#endif
          m_inRebootMixxxView(false),
          m_pDeveloperToolsDlg(nullptr),
          m_pPrefDlg(nullptr),
          m_toolTipsCfg(mixxx::preferences::Tooltips::On) {
    DEBUG_ASSERT(pCoreServices);
    // These depend on the settings
#ifdef __LINUX__
    // If the desktop features a global menubar and we'll go fullscreen during
    // startup, set Qt::AA_DontUseNativeMenuBar so the menubar is placed in the
    // window like it's done in slotViewFullScreen(). On other desktops this
    // attribute has no effect. This is a safe alternative to setNativeMenuBar()
    // which can cause a crash when using menu shortcuts like Alt+F after resetting
    // the menubar. See https://github.com/mixxxdj/mixxx/issues/11320
    if (m_supportsGlobalMenuBar) {
        bool fullscreenPref = m_pCoreServices->getSettings()->getValue<bool>(
                ConfigKey("[Config]", "StartInFullscreen"));
        QApplication::setAttribute(
                Qt::AA_DontUseNativeMenuBar,
                CmdlineArgs::Instance().getStartInFullscreen() || fullscreenPref);
    }
#endif // __LINUX__
    createMenuBar();
    m_pMenuBar->hide();

    initializeWindow();

    // Show launch image immediately so the user knows Mixxx is starting
    m_pSkinLoader = std::make_unique<mixxx::skin::SkinLoader>(m_pCoreServices->getSettings());
    m_pLaunchImage = m_pSkinLoader->loadLaunchImage(this);
    m_pCentralWidget = (QWidget*)m_pLaunchImage;
    setCentralWidget(m_pCentralWidget);

    show();

#ifdef __LINUX__
    // Bite DJ: the on-screen keyboard follows focus, see requestOnScreenKeyboard().
    connect(qApp,
            &QApplication::focusChanged,
            this,
            [](QWidget* pOld, QWidget* pNow) {
                Q_UNUSED(pOld);
                requestOnScreenKeyboard(isTextEntryWidget(pNow));
            });
#endif

    m_pGuiTick = new GuiTick();
    m_pVisualsManager = new VisualsManager();
}

#ifdef MIXXX_USE_QOPENGL
void MixxxMainWindow::initializeQOpenGL() {
    if (!CmdlineArgs::Instance().getSafeMode()) {
        QOpenGLContext context;
        context.setFormat(WaveformWidgetFactory::getSurfaceFormat(m_pCoreServices->getSettings()));
        if (context.create()) {
            // This widget and its QOpenGLWindow will be used to query QOpenGL
            // information (version, driver, etc) in WaveformWidgetFactory.
            // The "SharedGLContext" terminology here doesn't really apply,
            // but allows us to take advantage of the existing classes.
            WInitialGLWidget* widget = new WInitialGLWidget(this);
            widget->setGeometry(QRect(0, 0, 3, 3));
            SharedGLContext::setWidget(widget);
            // When the widget's QOpenGLWindow has been initialized, we continue
            // with the actual initialization
            connect(widget, &WInitialGLWidget::onInitialized, this, &MixxxMainWindow::initialize);
            widget->show();
            return;
        }
        qDebug() << "QOpenGLContext::create() failed";
    }
    qInfo() << "Initializing without OpenGL";
    initialize();
}
#endif

void MixxxMainWindow::initialize() {
    m_pCoreServices->getControlIndicatorTimer()->setLegacyVsyncEnabled(true);

    UserSettingsPointer pConfig = m_pCoreServices->getSettings();

    // Bite DJ: tooltips are globally disabled regardless of the
    // [Controls],Tooltips setting; the unit is touch-only and tooltips just
    // get in the way. MixxxApplication::notify() swallows QEvent::ToolTip
    // app-wide; this keeps the QOpenGL tooltip path (which calls
    // QToolTip::showText() directly, bypassing event delivery) in line.
    m_toolTipsCfg = mixxx::preferences::Tooltips::Off;
#ifdef MIXXX_USE_QOPENGL
    ToolTipQOpenGL::singleton().setActive(false);
#endif

#ifdef __ENGINEPRIME__
    // Initialise library exporter
    // This has to be done before switching to fullscreen
    m_pLibraryExporter = m_pCoreServices->getLibrary()->makeLibraryExporter(this);
    connect(m_pCoreServices->getLibrary().get(),
            &Library::exportLibrary,
            m_pLibraryExporter.get(),
            &mixxx::LibraryExporter::slotRequestExport);
    connect(m_pCoreServices->getLibrary().get(),
            &Library::exportCrate,
            m_pLibraryExporter.get(),
            &mixxx::LibraryExporter::slotRequestExportWithInitialCrate);
#endif

    // Turn on fullscreen mode
    // if we were told to start in fullscreen mode on the command-line
    // or if the user chose to always start in fullscreen mode.
    // The Fullscreen menu item is refreshed in connectMenuBar()
    bool fullscreenPref = m_pCoreServices->getSettings()->getValue<bool>(
            ConfigKey("[Config]", "StartInFullscreen"));
    if ((CmdlineArgs::Instance().getStartInFullscreen() || fullscreenPref) &&
            // could be we're fullscreen already after setGeomtery(previousGeometry)
            !isFullScreen()) {
        showFullScreen();
    }

    initializationProgressUpdate(65, tr("skin"));

    // Install an event filter to catch certain QT events, such as tooltips.
    // This allows us to turn off tooltips.
    installEventFilter(m_pCoreServices->getKeyboardEventFilter().get());

    auto pPlayerManager = m_pCoreServices->getPlayerManager();
    DEBUG_ASSERT(pPlayerManager);
    const QStringList visualGroups = pPlayerManager->getVisualPlayerGroups();
    for (const QString& group : visualGroups) {
        m_pVisualsManager->addDeck(group);
    }
    connect(pPlayerManager.get(),
            &PlayerManagerInterface::numberOfDecksChanged,
            this,
            [this](int decks) {
                for (int i = 0; i < decks; ++i) {
                    QString group = PlayerManager::groupForDeck(i);
                    m_pVisualsManager->addDeckIfNotExist(group);
                }
            });
    connect(pPlayerManager.get(),
            &PlayerManagerInterface::numberOfSamplersChanged,
            this,
            [this](int decks) {
                for (int i = 0; i < decks; ++i) {
                    QString group = PlayerManager::groupForSampler(i);
                    m_pVisualsManager->addDeckIfNotExist(group);
                }
            });

#ifndef MIXXX_USE_QOPENGL
    // Before creating the first skin we need to create a QGLWidget so that all
    // the QGLWidget's we create can use it as a shared QGLContext.
    if (!CmdlineArgs::Instance().getSafeMode() && QGLFormat::hasOpenGL()) {
        QGLFormat glFormat;
        glFormat.setDirectRendering(true);
        glFormat.setDoubleBuffer(true);
        glFormat.setDepth(false);
        // Disable waiting for vertical Sync
        // This can be enabled when using a single Threads for each QGLContext
        // Setting 1 causes QGLContext::swapBuffer to sleep until the next VSync
#if defined(__APPLE__)
        // On OS X, syncing to vsync has good performance FPS-wise and
        // eliminates tearing.
        glFormat.setSwapInterval(1);
#else
        // Otherwise, turn VSync off because it could cause horrible FPS on
        // Linux.
        // TODO(XXX): Make this configurable.
        // TODO(XXX): What should we do on Windows?
        glFormat.setSwapInterval(0);
#endif
        glFormat.setRgba(true);
        QGLFormat::setDefaultFormat(glFormat);

        WGLWidget* pContextWidget = new WGLWidget(this);
        pContextWidget->setGeometry(QRect(0, 0, 3, 3));
        pContextWidget->hide();
        SharedGLContext::setWidget(pContextWidget);
    }
#endif

    WaveformWidgetFactory::createInstance(); // takes a long time
    WaveformWidgetFactory::instance()->setConfig(m_pCoreServices->getSettings());
    WaveformWidgetFactory::instance()->startVSync(m_pGuiTick, m_pVisualsManager);

    connect(this,
            &MixxxMainWindow::skinLoaded,
            m_pCoreServices->getLibrary().get(),
            &Library::onSkinLoadFinished);

    connect(this,
            &MixxxMainWindow::skinLoaded,
            WaveformWidgetFactory::instance(),
            &WaveformWidgetFactory::slotSkinLoaded);

    // Initialize preference dialog
    m_pPrefDlg = new DlgPreferences(
            m_pCoreServices->getScreensaverManager(),
            m_pSkinLoader,
            m_pCoreServices->getSoundManager(),
            m_pCoreServices->getControllerManager(),
            m_pCoreServices->getVinylControlManager(),
            m_pCoreServices->getEffectsManager(),
            m_pCoreServices->getSettingsManager(),
            m_pCoreServices->getLibrary());
    m_pPrefDlg->setWindowIcon(QIcon(MIXXX_ICON_PATH));
    m_pPrefDlg->setHidden(true);
    connect(m_pPrefDlg,
            &DlgPreferences::tooltipModeChanged,
            this,
            &MixxxMainWindow::slotTooltipModeChanged);
    connect(m_pPrefDlg,
            &DlgPreferences::reloadUserInterface,
            this,
            &MixxxMainWindow::rebootMixxxView,
            Qt::DirectConnection);
    // Bite DJ: daylight mode inverts colours as the skin is parsed — the
    // waveform renderers, knob images and skin colours all take theirs at
    // construction — so the switch is a skin reload rather than a repaint.
    if (HighContrast* pHighContrast = HighContrast::tryInstance()) {
        connect(pHighContrast,
                &HighContrast::enabledChanged,
                this,
                &MixxxMainWindow::slotHighContrastChanged);
    }
    // Bite DJ: same story for the CJK font — it is spliced into each stylesheet
    // as the skin is parsed, so changing which one is used is a skin reload.
    if (CharacterPriority* pCharacterPriority = CharacterPriority::tryInstance()) {
        m_characterPriorityDebounce.setSingleShot(true);
        connect(&m_characterPriorityDebounce,
                &QTimer::timeout,
                this,
                &MixxxMainWindow::slotApplyCharacterPriority);
        connect(pCharacterPriority,
                &CharacterPriority::priorityChanged,
                this,
                &MixxxMainWindow::slotCharacterPriorityChanged);
    }
    // Bite DJ: waveform orientation is fixed when a waveform renderer is set
    // up, and the two layouts are different widget trees — a skin reload.
    if (WaveformOrientation* pOrientation = WaveformOrientation::tryInstance()) {
        connect(pOrientation,
                &WaveformOrientation::verticalChanged,
                this,
                &MixxxMainWindow::slotWaveformOrientationChanged);
    }
    // Bite DJ: a theme's colours are baked into every stylesheet and skin
    // image when the skin is parsed, so a new palette is a skin reload too.
    if (SkinTheme* pSkinTheme = SkinTheme::tryInstance()) {
        connect(pSkinTheme,
                &SkinTheme::paletteChanged,
                this,
                &MixxxMainWindow::slotSkinThemeChanged);
    }
#ifndef __APPLE__
    connect(m_pPrefDlg,
            &DlgPreferences::menuBarAutoHideChanged,
            this,
            &MixxxMainWindow::slotUpdateMenuBarAltKeyConnection,
            Qt::DirectConnection);
#endif

    // Connect signals to the menubar. Should be done before emit skinLoaded.
    connectMenuBar();

    QWidget* oldWidget = m_pCentralWidget;

    tryParseAndSetDefaultStyleSheet();

    if (!loadConfiguredSkin()) {
        reportCriticalErrorAndQuit(
                "default skin cannot be loaded - see <b>mixxx</b> trace for more information");
        m_pCentralWidget = oldWidget;
        //TODO (XXX) add dialog to warn user and launch skin choice page
    } else {
        m_pMenuBar->setStyleSheet(m_pCentralWidget->styleSheet());
    }

    // Check direct rendering and warn user if they don't have it
    if (!CmdlineArgs::Instance().getSafeMode()) {
        checkDirectRendering();
    }

    // Sound hardware setup
    // Try to open configured devices. If that fails, the dialog helpers below
    // publish a warning to the in-skin NotificationStrip and let startup
    // continue without audio; the user reconfigures via Settings → Audio.
    bool retryClicked;
    SoundDeviceStatus setupResult = SoundDeviceStatus::Ok;
    do {
        retryClicked = false;
        setupResult = m_pCoreServices->getSoundManager()->setupDevices();
        if (setupResult == SoundDeviceStatus::ErrorDeviceCount ||
                setupResult == SoundDeviceStatus::ErrorExcessiveOutputChannel) {
            if (soundDeviceBusyDlg(&retryClicked) != QDialog::Accepted) {
                exit(0);
            }
        } else if (setupResult != SoundDeviceStatus::Ok) {
            if (soundDeviceErrorMsgDlg(setupResult, &retryClicked) !=
                    QDialog::Accepted) {
                exit(0);
            }
        }
    } while (retryClicked);

    // Test for at least one output device. The Bite DJ replacement for the
    // legacy noOutputDlg modal is a single notification that returns Accepted
    // with continueClicked=true, so this loop fires once at most.
    while (m_pCoreServices->getSoundManager()->getConfig().getOutputs().isEmpty()) {
        bool continueClicked = false;
        if (noOutputDlg(&continueClicked) != QDialog::Accepted) {
            exit(0);
        }
        if (continueClicked) {
            break;
        }
    }

    // Bite DJ: do not write sounddevices.xml on startup. Stock Mixxx writes
    // unconditionally here so an "accept no outputs" run through the legacy
    // Reconfigure modal persists. The Bite DJ UI replaces that modal with the
    // in-skin Audio settings sub-page, and SoundManager::setConfig() already
    // writes on its own success when the user reconfigures from there. A
    // startup write is therefore redundant on the working path, and actively
    // destructive on the missing-device path: SoundManagerConfig::readFromDisk
    // silently drops <SoundDevice> entries whose name doesn't match any
    // currently-present device (soundmanagerconfig.cpp:124), and the resulting
    // empty config still returns SoundDeviceStatus::Ok from setupDevices, so
    // any gate keyed on setupResult would still clobber the saved routing for
    // an unplugged device. Skipping the write entirely keeps the last-known-
    // good file on disk until the user explicitly picks a device.

    // this has to be after the OpenGL widgets are created or depending on a
    // million different variables the first waveform may be horribly
    // corrupted. See bug 521509 -- bkgood ?? -- vrince
    setCentralWidget(m_pCentralWidget);

#ifndef __APPLE__
    // Bite DJ: the menu bar auto-hides by default (hide_menubar defaults
    // to enabled) and we never ask for permission via the legacy
    // "Allow Mixxx to hide the menu bar?" dialog.
    slotUpdateMenuBarAltKeyConnection();
#endif

    // Show the menubar after the launch image is replaced by the skin widget,
    // otherwise it would shift the launch image shortly before the skin is visible.
    m_pMenuBar->show();

    // The launch image widget is automatically disposed, but we still have a
    // pointer to it.
    m_pLaunchImage = nullptr;

    connect(pPlayerManager.get(),
            &PlayerManager::noMicrophoneInputConfigured,
            this,
            &MixxxMainWindow::slotNoMicrophoneInputConfigured);
    connect(pPlayerManager.get(),
            &PlayerManager::noAuxiliaryInputConfigured,
            this,
            &MixxxMainWindow::slotNoAuxiliaryInputConfigured);
    connect(pPlayerManager.get(),
            &PlayerManager::noDeckPassthroughInputConfigured,
            this,
            &MixxxMainWindow::slotNoDeckPassthroughInputConfigured);
    connect(pPlayerManager.get(),
            &PlayerManager::noVinylControlInputConfigured,
            this,
            &MixxxMainWindow::slotNoVinylControlInputConfigured);

    connect(&PlayerInfo::instance(),
            &PlayerInfo::currentPlayingTrackChanged,
            this,
            &MixxxMainWindow::slotUpdateWindowTitle);

    // Start Auto DJ if the cmdline arg is passed.
    if (CmdlineArgs::Instance().getStartAutoDJ()) {
        qDebug("Enabling Auto DJ from CLI flag.");
        ControlObject::set(ConfigKey("[AutoDJ]", "enabled"), 1.0);
    }
}

MixxxMainWindow::~MixxxMainWindow() {
    Timer t("~MixxxMainWindow");
    t.start();

    // Save the current window state (position, maximized, etc)
    // Note(ronso0): Unfortunately saveGeometry() also stores the fullscreen state.
    // On next start restoreGeometry would enable fullscreen mode even though that
    // might not be requested (no '--fullscreen' command line arg and
    // [Config],StartInFullscreen is '0'.
    // https://github.com/mixxxdj/mixxx/issues/10005
    // So let's quit fullscreen if StartInFullscreen is not checked in Preferences.
    bool fullscreenPref = m_pCoreServices->getSettings()->getValue<bool>(
            ConfigKey("[Config]", "StartInFullscreen"));
    if (isFullScreen() && !fullscreenPref) {
        // Simply maximize the window so we can store a geometry that fits the screen.
        // Don't call slotViewFullScreen(false) (calls showNormal()) because that
        // can make the main window incl. window decoration too large for the screen.
#ifndef __APPLE__
        // Before, store the expected window state so eventFilter() will ignore
        // the following QWindowChangeEvent and not recreate & re-sync the menu bar.
        m_prevState = Qt::WindowMaximized;
#endif
        showMaximized();
    }
    m_pCoreServices->getSettings()->set(ConfigKey("[MainWindow]", "geometry"),
            QString(saveGeometry().toBase64()));
    m_pCoreServices->getSettings()->set(ConfigKey("[MainWindow]", "state"),
            QString(saveState().toBase64()));

    // GUI depends on KeyboardEventFilter, PlayerManager, Library
    qDebug() << t.elapsed(false).debugMillisWithUnit() << "deleting skin";
    m_pCentralWidget = nullptr;
    QPointer<QWidget> pSkin(centralWidget());
    setCentralWidget(nullptr);
    if (!pSkin.isNull()) {
        QCoreApplication::sendPostedEvents(pSkin, QEvent::DeferredDelete);
    }
    // Our central widget is now deleted.
    VERIFY_OR_DEBUG_ASSERT(pSkin.isNull()) {
        qWarning() << "Central widget was not deleted by our sendPostedEvents trick.";
    }

    // Delete Controls created by skins
    qDeleteAll(m_skinCreatedControls);
    m_skinCreatedControls.clear();

    // TODO() Verify if this comment still applies:
    // WMainMenuBar holds references to controls so we need to delete it
    // before MixxxMainWindow is destroyed. QMainWindow calls deleteLater() in
    // setMenuBar() but we need to delete it now so we can ask for
    // DeferredDelete events to be processed for it. Once Mixxx shutdown lives
    // outside of MixxxMainWindow the parent relationship will directly destroy
    // the WMainMenuBar and this will no longer be a problem.
    qDebug() << t.elapsed(false).debugMillisWithUnit() << "deleting menubar";

    QPointer<WMainMenuBar> pMenuBar = m_pMenuBar.toWeakRef();
    DEBUG_ASSERT(menuBar() == m_pMenuBar.get());
    // We need to reset the parented pointer here that it does not become a
    // dangling pointer after the object has been deleted.
    m_pMenuBar = nullptr;
    setMenuBar(nullptr);
    if (!pMenuBar.isNull()) {
        QCoreApplication::sendPostedEvents(pMenuBar, QEvent::DeferredDelete);
    }
    // Our main menu is now deleted.
    VERIFY_OR_DEBUG_ASSERT(pMenuBar.isNull()) {
        qWarning() << "WMainMenuBar was not deleted by our sendPostedEvents trick.";
    }

    qDebug() << t.elapsed(false).debugMillisWithUnit() << "deleting DeveloperToolsDlg";
    delete m_pDeveloperToolsDlg;

#ifdef __ENGINEPRIME__
    qDebug() << t.elapsed(false).debugMillisWithUnit() << "deleting LibraryExporter";
    m_pLibraryExporter.reset();
#endif

    qDebug() << t.elapsed(false).debugMillisWithUnit() << "deleting DlgPreferences";
    delete m_pPrefDlg;

    m_pCoreServices->getControlIndicatorTimer()->setLegacyVsyncEnabled(false);

    WaveformWidgetFactory::destroy();

    delete m_pGuiTick;
    delete m_pVisualsManager;
}

void MixxxMainWindow::initializeWindow() {
    // be sure createMenuBar() is called first
    DEBUG_ASSERT(m_pMenuBar);

    QPalette Pal(palette());
    // safe default QMenuBar background
    QColor MenuBarBackground(m_pMenuBar->palette().color(QPalette::Window));
    Pal.setColor(QPalette::Window, QColor(0x202020));
    setAutoFillBackground(true);
    setPalette(Pal);
    // restore default QMenuBar background
    Pal.setColor(QPalette::Window, MenuBarBackground);
    m_pMenuBar->setPalette(Pal);

    // Restore the current window state (position, maximized, etc).
    // This will also restore fullscreen and thereby create a seamless
    // start if we did shut down while in fullscreen mode and with
    // [Config],StartInFullscreen = 1
    // (slotViewFullScreen(true) in  initialize() is a no-op then)
    restoreGeometry(QByteArray::fromBase64(
            m_pCoreServices->getSettings()
                    ->getValueString(ConfigKey("[MainWindow]", "geometry"))
                    .toUtf8()));
    restoreState(QByteArray::fromBase64(
            m_pCoreServices->getSettings()
                    ->getValueString(ConfigKey("[MainWindow]", "state"))
                    .toUtf8()));

    setWindowIcon(QIcon(MIXXX_ICON_PATH));
    slotUpdateWindowTitle(TrackPointer());
}

QDialog::DialogCode MixxxMainWindow::soundDeviceErrorDlg(
        const QString& title, const QString& text, bool* retryClicked) {
    *retryClicked = false;
    if (Notifications* pNotifications = Notifications::tryInstance()) {
        pNotifications->publish(
                title + tr(" — open Settings → Audio to reconfigure"),
                Notifications::Severity::Warning);
    } else {
        qWarning() << "soundDeviceErrorDlg:" << title << "—" << text;
    }
    return QDialog::Accepted;
}

QDialog::DialogCode MixxxMainWindow::soundDeviceBusyDlg(bool* retryClicked) {
    QString title(tr("Sound Device Busy"));
    QString text(
            "<html> <p>" %
                    tr("Mixxx was unable to open all the configured sound devices.") +
            "</p> <p>" %
                    m_pCoreServices->getSoundManager()->getErrorDeviceName() %
                    " is used by another application or not plugged in."
                    "</p><ul>"
                    "<li>" %
                    tr("<b>Retry</b> after closing the other application "
                       "or reconnecting a sound device") %
                    "</li>"
                    "<li>" %
                    tr("<b>Reconfigure</b> Mixxx's sound device settings.") %
                    "</li>"
                    "<li>" %
                    tr("Get <b>Help</b> from the Mixxx Wiki.") %
                    "</li>"
                    "<li>" %
                    tr("<b>Exit</b> Mixxx.") %
                    "</li>"
                    "</ul></html>");
    return soundDeviceErrorDlg(title, text, retryClicked);
}

QDialog::DialogCode MixxxMainWindow::soundDeviceErrorMsgDlg(
        SoundDeviceStatus status, bool* retryClicked) {
    QString title(tr("Sound Device Error"));
    QString text("<html> <p>" %
                    tr("Mixxx was unable to open all the configured sound "
                       "devices.") +
            "</p> <p>" %
                    m_pCoreServices->getSoundManager()
                            ->getLastErrorMessage(status)
                            .replace("\n", "<br/>") %
                    "</p><ul>"
                    "<li>" %
                    tr("<b>Retry</b> after fixing an issue") %
                    "</li>"
                    "<li>" %
                    tr("<b>Reconfigure</b> Mixxx's sound device settings.") %
                    "</li>"
                    "<li>" %
                    tr("Get <b>Help</b> from the Mixxx Wiki.") %
                    "</li>"
                    "<li>" %
                    tr("<b>Exit</b> Mixxx.") %
                    "</li>"
                    "</ul></html>");
    return soundDeviceErrorDlg(title, text, retryClicked);
}

QDialog::DialogCode MixxxMainWindow::noOutputDlg(bool* continueClicked) {
    // Bite DJ: in-skin replacement for the legacy 3-button modal
    // (Continue / Reconfigure / Exit). Always sets continueClicked so the
    // mainwindow startup loop exits after one iteration, and publishes a
    // warning that points the user at the Audio settings sub-page.
    *continueClicked = true;
    if (Notifications* pNotifications = Notifications::tryInstance()) {
        pNotifications->publish(
                tr("No audio output. Open Settings → Audio to pick a device."),
                Notifications::Severity::Warning);
    } else {
        qWarning() << "noOutputDlg: no Notifications instance yet";
    }
    return QDialog::Accepted;
}

void MixxxMainWindow::slotUpdateWindowTitle(TrackPointer pTrack) {
    QString appTitle = VersionStore::applicationName();
    QString filePath;

    // If we have a track, use getInfo() to format a summary string and prepend
    // it to the title.
    // TODO(rryan): Does this violate Mac App Store policies?
    if (pTrack) {
        QString trackInfo = pTrack->getInfo();
        if (!trackInfo.isEmpty()) {
            appTitle = QString("%1 | %2").arg(trackInfo, appTitle);
        }
        filePath = pTrack->getLocation();
    }
    setWindowTitle(appTitle);

    // Display a draggable proxy icon for the track in the title bar on
    // platforms that support it, e.g. macOS
    setWindowFilePath(filePath);
}

void MixxxMainWindow::createMenuBar() {
    ScopedTimer t(u"MixxxMainWindow::createMenuBar");
    DEBUG_ASSERT(m_pCoreServices->getKeyboardConfig());
    m_pMenuBar = make_parented<WMainMenuBar>(
            this, m_pCoreServices->getSettings(), m_pCoreServices->getKeyboardConfig().get());
    if (m_pCentralWidget) {
        m_pMenuBar->setStyleSheet(m_pCentralWidget->styleSheet());
    }
    setMenuBar(m_pMenuBar);
}

void MixxxMainWindow::connectMenuBar() {
    // This function might be invoked multiple times on startup
    // so all connections must be unique!

    ScopedTimer t(u"MixxxMainWindow::connectMenuBar");
    connect(this,
            &MixxxMainWindow::skinLoaded,
            m_pMenuBar,
            &WMainMenuBar::onNewSkinLoaded,
            Qt::UniqueConnection);

    // Misc
    connect(m_pMenuBar,
            &WMainMenuBar::quit,
            this,
            &MixxxMainWindow::close,
            Qt::UniqueConnection);
    connect(m_pMenuBar,
            &WMainMenuBar::showPreferences,
            this,
            &MixxxMainWindow::slotOptionsPreferences,
            Qt::UniqueConnection);
    connect(m_pMenuBar,
            &WMainMenuBar::loadTrackToDeck,
            this,
            &MixxxMainWindow::slotFileLoadSongPlayer,
            Qt::UniqueConnection);

    connect(m_pMenuBar,
            &WMainMenuBar::showKeywheel,
            this,
            &MixxxMainWindow::slotShowKeywheel,
            Qt::UniqueConnection);
#ifndef __APPLE__
    // Menubar auto-hide
    connect(m_pMenuBar,
            &WMainMenuBar::menubarAutoHideChanged,
            this,
            &MixxxMainWindow::slotUpdateMenuBarAltKeyConnection,
            Qt::UniqueConnection);
#endif

    // Fullscreen
    connect(m_pMenuBar,
            &WMainMenuBar::toggleFullScreen,
            this,
            &MixxxMainWindow::slotViewFullScreen,
            Qt::UniqueConnection);
    connect(this,
            &MixxxMainWindow::fullScreenChanged,
            m_pMenuBar,
            &WMainMenuBar::onFullScreenStateChange,
            Qt::UniqueConnection);
    // Refresh the Fullscreen checkbox for the case we went fullscreen earlier
    m_pMenuBar->onFullScreenStateChange(isFullScreen());

    // Keyboard shortcuts
    connect(m_pMenuBar,
            &WMainMenuBar::toggleKeyboardShortcuts,
            m_pCoreServices.get(),
            &mixxx::CoreServices::slotOptionsKeyboard,
            Qt::UniqueConnection);

    // Help
    connect(m_pMenuBar,
            &WMainMenuBar::showAbout,
            this,
            &MixxxMainWindow::slotHelpAbout,
            Qt::UniqueConnection);

    // Developer
    connect(m_pMenuBar,
            &WMainMenuBar::reloadSkin,
            this,
            &MixxxMainWindow::rebootMixxxView,
            Qt::UniqueConnection);
    connect(m_pMenuBar,
            &WMainMenuBar::toggleDeveloperTools,
            this,
            &MixxxMainWindow::slotDeveloperTools,
            Qt::UniqueConnection);

    if (m_pCoreServices->getRecordingManager()) {
        connect(m_pCoreServices->getRecordingManager().get(),
                &RecordingManager::isRecording,
                m_pMenuBar,
                &WMainMenuBar::onRecordingStateChange,
                Qt::UniqueConnection);
        connect(m_pMenuBar,
                &WMainMenuBar::toggleRecording,
                m_pCoreServices->getRecordingManager().get(),
                &RecordingManager::slotSetRecording,
                Qt::UniqueConnection);
        m_pMenuBar->onRecordingStateChange(
                m_pCoreServices->getRecordingManager()->isRecordingActive());
    }

#ifdef __BROADCAST__
    if (m_pCoreServices->getBroadcastManager()) {
        connect(m_pCoreServices->getBroadcastManager().get(),
                &BroadcastManager::broadcastEnabled,
                m_pMenuBar,
                &WMainMenuBar::onBroadcastingStateChange,
                Qt::UniqueConnection);
        connect(m_pMenuBar,
                &WMainMenuBar::toggleBroadcasting,
                m_pCoreServices->getBroadcastManager().get(),
                &BroadcastManager::setEnabled,
                Qt::UniqueConnection);
        m_pMenuBar->onBroadcastingStateChange(m_pCoreServices->getBroadcastManager()->isEnabled());
    }
#endif

#ifdef __VINYLCONTROL__
    if (m_pCoreServices->getVinylControlManager()) {
        connect(m_pMenuBar,
                &WMainMenuBar::toggleVinylControl,
                m_pCoreServices->getVinylControlManager().get(),
                &VinylControlManager::toggleVinylControl,
                Qt::UniqueConnection);
        connect(m_pCoreServices->getVinylControlManager().get(),
                &VinylControlManager::vinylControlDeckEnabled,
                m_pMenuBar,
                &WMainMenuBar::onVinylControlDeckEnabledStateChange,
                Qt::UniqueConnection);
    }
#endif

    auto pPlayerManager = m_pCoreServices->getPlayerManager();
    if (pPlayerManager) {
        connect(pPlayerManager.get(),
                &PlayerManager::numberOfDecksChanged,
                m_pMenuBar,
                &WMainMenuBar::onNumberOfDecksChanged,
                Qt::UniqueConnection);
        m_pMenuBar->onNumberOfDecksChanged(pPlayerManager->numberOfDecks());
    }

    if (m_pCoreServices->getTrackCollectionManager()) {
        connect(m_pMenuBar,
                &WMainMenuBar::rescanLibrary,
                m_pCoreServices->getTrackCollectionManager().get(),
                &TrackCollectionManager::startLibraryScan,
                Qt::UniqueConnection);
        connect(m_pCoreServices->getTrackCollectionManager().get(),
                &TrackCollectionManager::libraryScanStarted,
                m_pMenuBar,
                &WMainMenuBar::onLibraryScanStarted,
                Qt::UniqueConnection);
        connect(m_pCoreServices->getTrackCollectionManager().get(),
                &TrackCollectionManager::libraryScanFinished,
                m_pMenuBar,
                &WMainMenuBar::onLibraryScanFinished,
                Qt::UniqueConnection);
    }

    if (m_pCoreServices->getLibrary()) {
        connect(m_pMenuBar,
                &WMainMenuBar::createCrate,
                m_pCoreServices->getLibrary().get(),
                &Library::slotCreateCrate,
                Qt::UniqueConnection);
        connect(m_pMenuBar,
                &WMainMenuBar::createPlaylist,
                m_pCoreServices->getLibrary().get(),
                &Library::slotCreatePlaylist,
                Qt::UniqueConnection);
    }

#ifdef __ENGINEPRIME__
    DEBUG_ASSERT(m_pLibraryExporter);
    connect(m_pMenuBar,
            &WMainMenuBar::exportLibrary,
            m_pLibraryExporter.get(),
            &mixxx::LibraryExporter::slotRequestExport,
            Qt::UniqueConnection);
#endif
}

/// Enable/disable listening to Alt key press for toggling the menubar.
#ifndef __APPLE__
void MixxxMainWindow::slotUpdateMenuBarAltKeyConnection() {
    if (!m_pCoreServices->getKeyboardEventFilter() || !m_pMenuBar) {
        return;
    }

    // Bite DJ: auto-hide is the default; the config key only persists an
    // explicit opt-out via View > Auto-hide menu bar.
    if (m_pCoreServices->getSettings()->getValue<bool>(kHideMenuBarConfigKey, true)) {
        // with Qt::UniqueConnection we don't need to check whether we're already connected
        connect(m_pCoreServices->getKeyboardEventFilter().get(),
                &KeyboardEventFilter::altPressedWithoutKeys,
                m_pMenuBar,
                &WMainMenuBar::slotToggleMenuBar,
                Qt::UniqueConnection);
        m_pMenuBar->hideMenuBar();
    } else {
        disconnect(m_pCoreServices->getKeyboardEventFilter().get(),
                &KeyboardEventFilter::altPressedWithoutKeys,
                m_pMenuBar,
                &WMainMenuBar::slotToggleMenuBar);
        m_pMenuBar->showMenuBar();
    }
}
#endif

void MixxxMainWindow::slotFileLoadSongPlayer(int deck) {
    QString group = PlayerManager::groupForDeck(deck - 1);

    QString loadTrackText = tr("Load track to Deck %1").arg(QString::number(deck));
    QString deckWarningMessage = tr("Deck %1 is currently playing a track.")
            .arg(QString::number(deck));
    QString areYouSure = tr("Are you sure you want to load a new track?");

    if (ControlObject::get(ConfigKey(group, "play")) > 0.0) {
        int ret = QMessageBox::warning(this,
                VersionStore::applicationName(),
                deckWarningMessage + "\n" + areYouSure,
                QMessageBox::Yes | QMessageBox::No,
                QMessageBox::No);

        if (ret != QMessageBox::Yes) {
            return;
        }
    }

    UserSettingsPointer pConfig = m_pCoreServices->getSettings();
    QString trackPath =
            QFileDialog::getOpenFileName(
                    this,
                    loadTrackText,
                    pConfig->getValueString(mixxx::library::prefs::kLegacyDirectoryConfigKey),
                    QString("Audio (%1)")
                            .arg(SoundSourceProxy::getSupportedFileNamePatterns().join(" ")));

    if (!trackPath.isNull()) {
        // The user has picked a file via a file dialog. This means the system
        // sandboxer (if we are sandboxed) has granted us permission to this
        // folder. Create a security bookmark while we have permission so that
        // we can access the folder on future runs. We need to canonicalize the
        // path so we first wrap the directory string with a QDir.
        mixxx::FileInfo fileInfo(trackPath);
        Sandbox::createSecurityToken(&fileInfo);

        m_pCoreServices->getPlayerManager()->slotLoadToDeck(trackPath, deck);
    }
}

void MixxxMainWindow::slotDeveloperTools(bool visible) {
    if (visible) {
        if (m_pDeveloperToolsDlg == nullptr) {
            UserSettingsPointer pConfig = m_pCoreServices->getSettings();
            m_pDeveloperToolsDlg = new DlgDeveloperTools(this, pConfig);
            connect(m_pDeveloperToolsDlg,
                    &DlgDeveloperTools::destroyed,
                    this,
                    &MixxxMainWindow::slotDeveloperToolsClosed);
            connect(this,
                    &MixxxMainWindow::closeDeveloperToolsDlgChecked,
                    m_pDeveloperToolsDlg,
                    &DlgDeveloperTools::done);
            connect(m_pDeveloperToolsDlg,
                    &DlgDeveloperTools::destroyed,
                    m_pMenuBar,
                    &WMainMenuBar::onDeveloperToolsHidden);
        }
        m_pMenuBar->onDeveloperToolsShown();
        m_pDeveloperToolsDlg->show();
        m_pDeveloperToolsDlg->activateWindow();
    } else {
        emit closeDeveloperToolsDlgChecked(0);
    }
}

void MixxxMainWindow::slotDeveloperToolsClosed() {
    m_pDeveloperToolsDlg = nullptr;
}

void MixxxMainWindow::slotViewFullScreen(bool toggle) {
    if (isFullScreen() == toggle) {
        return;
    }

    // Just switch the window state here. eventFilter() will catch the
    // QWindowStateChangeEvent and inform the menu bar that fullscreen changed.
    if (toggle) {
        showFullScreen();
    } else {
        showNormal();
    }
}

void MixxxMainWindow::slotOptionsPreferences() {
    m_pPrefDlg->show();
    m_pPrefDlg->raise();
    m_pPrefDlg->activateWindow();
}

void MixxxMainWindow::slotNoVinylControlInputConfigured() {
    if (m_noVinylInputDialog && m_noVinylInputDialog->isVisible()) {
        // Don't show redundant dialogs.
        // They might be triggered be repeated controller or keyboard and
        // can lockup the GUI.
        return;
    }

    if (!m_noVinylInputDialog) {
        m_noVinylInputDialog = make_parented<QMessageBox>(
                QMessageBox::Warning,
                VersionStore::applicationName(),
                tr("There is no input device selected for this vinyl control.\n"
                   "Please select an input device in the sound hardware preferences first."),
                QMessageBox::Ok | QMessageBox::Cancel,
                this);
        m_noVinylInputDialog->setWindowModality(Qt::ApplicationModal);
        m_noVinylInputDialog->setDefaultButton(QMessageBox::Cancel);
    }
    m_noVinylInputDialog->exec();
    if (m_noVinylInputDialog->clickedButton() ==
            m_noVinylInputDialog->button(QMessageBox::Ok)) {
        m_pPrefDlg->show();
        m_pPrefDlg->showSoundHardwarePage();
    }
}

void MixxxMainWindow::slotNoDeckPassthroughInputConfigured() {
    if (m_noPassthroughInputDialog && m_noPassthroughInputDialog->isVisible()) {
        // Don't show redundant dialogs.
        // They might be triggered be repeated controller or keyboard and
        // can lockup the GUI.
        return;
    }

    if (!m_noPassthroughInputDialog) {
        m_noPassthroughInputDialog = make_parented<QMessageBox>(
                QMessageBox::Warning,
                VersionStore::applicationName(),
                tr("There is no input device selected for this passthrough control.\n"
                   "Please select an input device in the sound hardware preferences first."),
                QMessageBox::Ok | QMessageBox::Cancel,
                this);
        m_noPassthroughInputDialog->setWindowModality(Qt::ApplicationModal);
        m_noPassthroughInputDialog->setDefaultButton(QMessageBox::Cancel);
    }
    m_noPassthroughInputDialog->exec();
    if (m_noPassthroughInputDialog->clickedButton() ==
            m_noPassthroughInputDialog->button(QMessageBox::Ok)) {
        m_pPrefDlg->show();
        m_pPrefDlg->showSoundHardwarePage();
    }
}

void MixxxMainWindow::slotNoMicrophoneInputConfigured() {
    if (m_noMicInputDialog && m_noMicInputDialog->isVisible()) {
        // Don't show redundant dialogs.
        // They might be triggered be repeated controller or keyboard and
        // can lockup the GUI.
        return;
    }

    if (!m_noMicInputDialog) {
        m_noMicInputDialog = make_parented<QMessageBox>(
                QMessageBox::Warning,
                VersionStore::applicationName(),
                tr("There is no input device selected for this microphone.\n"
                   "Do you want to select an input device?"),
                QMessageBox::Ok | QMessageBox::Cancel,
                this);
        m_noMicInputDialog->setWindowModality(Qt::ApplicationModal);
        m_noMicInputDialog->setDefaultButton(QMessageBox::Cancel);
    }
    m_noMicInputDialog->exec();
    if (m_noMicInputDialog->clickedButton() ==
            m_noMicInputDialog->button(QMessageBox::Ok)) {
        m_pPrefDlg->show();
        m_pPrefDlg->showSoundHardwarePage();
    }
}

void MixxxMainWindow::slotNoAuxiliaryInputConfigured() {
    if (m_noAuxInputDialog && m_noAuxInputDialog->isVisible()) {
        // Don't show redundant dialogs.
        // They might be triggered be repeated controller or keyboard and
        // can lockup the GUI.
        return;
    }

    if (!m_noAuxInputDialog) {
        m_noAuxInputDialog = make_parented<QMessageBox>(
                QMessageBox::Warning,
                VersionStore::applicationName(),
                tr("There is no input device selected for this auxiliary.\n"
                   "Do you want to select an input device?"),
                QMessageBox::Ok | QMessageBox::Cancel,
                this);
        m_noAuxInputDialog->setWindowModality(Qt::ApplicationModal);
        m_noAuxInputDialog->setDefaultButton(QMessageBox::Cancel);
    }
    m_noAuxInputDialog->exec();
    if (m_noAuxInputDialog->clickedButton() ==
            m_noAuxInputDialog->button(QMessageBox::Ok)) {
        m_pPrefDlg->show();
        m_pPrefDlg->showSoundHardwarePage();
    }
}

void MixxxMainWindow::slotHelpAbout() {
    DlgAbout* about = new DlgAbout;
    about->show();
}

void MixxxMainWindow::slotShowKeywheel(bool toggle) {
    if (!m_pKeywheel) {
        m_pKeywheel = make_parented<DlgKeywheel>(this, m_pCoreServices->getSettings());
        // uncheck the menu item on window close
        connect(m_pKeywheel.get(),
                &DlgKeywheel::finished,
                m_pMenuBar,
                &WMainMenuBar::onKeywheelChange);
    }
    if (toggle) {
        m_pKeywheel->show();
        m_pKeywheel->raise();
    } else {
        m_pKeywheel->hide();
    }
}

void MixxxMainWindow::slotTooltipModeChanged(mixxx::preferences::Tooltips tt) {
    // Bite DJ: tooltips stay globally disabled, ignore preference changes.
    Q_UNUSED(tt);
    m_toolTipsCfg = mixxx::preferences::Tooltips::Off;
#ifdef MIXXX_USE_QOPENGL
    ToolTipQOpenGL::singleton().setActive(false);
#endif
}

void MixxxMainWindow::slotHighContrastChanged(bool enabled) {
    Q_UNUSED(enabled);
    rebootMixxxViewDeferred(tr("Switching display mode..."), tr("Display mode applied"));
}

void MixxxMainWindow::slotCharacterPriorityChanged() {
    // Coalesce a walk through the cycle button into one rebuild. Restarting a
    // single-shot timer is the whole mechanism; the rebuild reads the settled
    // value out of CharacterPriority when it finally parses the skin, so no
    // intermediate state has to be carried across.
    m_characterPriorityDebounce.start(kCharacterPriorityDebounceMs);
}

void MixxxMainWindow::slotApplyCharacterPriority() {
    // The strip elides right, so the informative words go first; "applied" is
    // spelled "set" to stay in the same width band as "Display mode applied".
    rebootMixxxViewDeferred(tr("Switching character priority..."),
            tr("Character priority set"));
}

void MixxxMainWindow::slotWaveformOrientationChanged(bool vertical) {
    Q_UNUSED(vertical);
    rebootMixxxViewDeferred(tr("Switching waveform layout..."),
            tr("Waveform layout applied"));
}

void MixxxMainWindow::slotSkinThemeChanged() {
    rebootMixxxViewDeferred(tr("Applying theme..."), tr("Theme applied"));
}

void MixxxMainWindow::rebootMixxxViewDeferred(
        const QString& startedMessage, const QString& finishedMessage) {
    // Never reboot from inside the toggle's own event handling: the tap is
    // still being delivered to a WPushButton that rebootMixxxView() is about
    // to delete. Deferring also lets the sticky message paint first — the
    // rebuild re-creates every widget and every waveform, which blocks the GUI
    // thread long enough to read as a freeze. Same busy/paint-delay handshake
    // the audio Apply uses; busy additionally swallows taps queued during the
    // rebuild instead of replaying them into the new widget tree.
    if (auto* pNotifications = Notifications::tryInstance()) {
        pNotifications->publishSticky(startedMessage, Notifications::Severity::Info);
        pNotifications->setBusy(true);
    }
    QTimer::singleShot(kSkinRebootPaintDelayMs, this, [this, finishedMessage]() {
        rebootMixxxView();
        if (auto* pNotifications = Notifications::tryInstance()) {
            pNotifications->setBusy(false);
            pNotifications->publish(finishedMessage, Notifications::Severity::Info);
        }
    });
}

void MixxxMainWindow::rebootMixxxView() {
    qDebug() << "Now in rebootMixxxView...";
    m_inRebootMixxxView = true;

    ScopedWaitCursor cursor;
    // safe geometry for later restoration
    const QRect initGeometry = geometry();

    // We need to tell the menu bar that we are about to delete the old skin and
    // create a new one. It holds "visibility" controls (e.g. "Show Samplers")
    // that need to be deleted -- otherwise we can't tell what features the skin
    // supports since the controls from the previous skin will be left over.
    m_pMenuBar->onNewSkinAboutToLoad();

    if (m_pCentralWidget) {
        m_pCentralWidget->hide();
        WaveformWidgetFactory::instance()->destroyWidgets();
        delete m_pCentralWidget;
        m_pCentralWidget = nullptr;
    }

    // Workaround for changing skins while fullscreen, just go out of fullscreen
    // mode. If you change skins while in fullscreen (on Linux, at least) the
    // window returns to 0,0 but and the backdrop disappears so it looks as if
    // it is not fullscreen, but acts as if it is.
    bool wasFullScreen = isFullScreen();
    if (wasFullScreen) {
        showMaximized();
    }

    tryParseAndSetDefaultStyleSheet();

    if (!loadConfiguredSkin()) {
        QMessageBox::critical(this,
                              tr("Error in skin file"),
                              tr("The selected skin cannot be loaded."));
        m_inRebootMixxxView = false;
        // m_pWidgetParent is NULL, we can't continue.
        return;
    }
    m_pMenuBar->setStyleSheet(m_pCentralWidget->styleSheet());

    setCentralWidget(m_pCentralWidget);
#ifdef __LINUX__
    // don't adjustSize() on Linux as this wouldn't use the entire available area
    // to paint the new skin with X11
    // https://github.com/mixxxdj/mixxx/issues/9309
#else
    adjustSize();
#endif

    if (wasFullScreen) {
        showFullScreen();
    } else {
        // Programmatic placement at this point is very problematic.
        // The screen() method returns stale data (primary screen)
        // until the user interacts with mixxx again. Keyboard shortcuts
        // do not count, moving window, opening menu etc does
        // Therefore the placement logic was removed by a simple geometry restore.
        // If the minimum size of the new skin is larger then the restored
        // geometry, the window will be enlarged right & bottom which is
        // safe as the menu is still reachable.
        setGeometry(initGeometry);
    }

    m_inRebootMixxxView = false;
    qDebug() << "rebootMixxxView DONE";
}

bool MixxxMainWindow::loadConfiguredSkin() {
    // TODO: use std::shared_ptr throughout skin widgets instead of these hacky get() calls
    m_pCentralWidget = m_pSkinLoader->loadConfiguredSkin(this,
            &m_skinCreatedControls,
            m_pCoreServices.get());
    if (centralWidget() == m_pLaunchImage) {
        initializationProgressUpdate(100, "");
    }
    emit skinLoaded();
    return m_pCentralWidget != nullptr;
}

/// Try to load default styles that can be overridden by skins
void MixxxMainWindow::tryParseAndSetDefaultStyleSheet() {
    const QString resPath = m_pCoreServices->getSettings()->getResourcePath();
    QFile file(resPath + "/skins/default.qss");
    if (file.open(QIODevice::ReadOnly)) {
        QByteArray fileBytes = file.readAll();
        QString style = QString::fromUtf8(fileBytes);
        setStyleSheet(style);
    } else {
        qWarning() << "Failed to load default skin styles /skins/default.qss!";
    }
}

/// Catch ToolTip and WindowStateChange events
bool MixxxMainWindow::eventFilter(QObject* obj, QEvent* event) {
    if (event->type() == QEvent::KeyPress) {
        // Enter and Escape end text entry: drop focus from the field so the
        // on-screen keyboard hides (focusChanged -> requestOnScreenKeyboard).
        // Most skin controls are NoFocus, so without this a
        // field tapped once keeps focus -- and the OSK stays up -- until
        // something else happens to take it.
        //
        // The event is not consumed: returnPressed/editingFinished, dialog
        // default buttons, delegate commit/revert and WSearchLineEdit's own
        // Enter/Escape handling all still run first. The clear is queued
        // behind them and skipped if the field already gave focus away or was
        // deleted (a closed delegate editor or dialog). Enter/Return is left
        // alone in multi-line editors, where it is a newline; Escape is not.
        // Only the focus widget is acted on, since an ignored key event is
        // re-filtered on its way up the parent chain.
        const auto* pKeyEvent = static_cast<QKeyEvent*>(event);
        const int key = pKeyEvent->key();
        auto* pWidget = qobject_cast<QWidget*>(obj);
        if ((key == Qt::Key_Escape || key == Qt::Key_Return || key == Qt::Key_Enter) &&
                pWidget && pWidget == QApplication::focusWidget() &&
                pWidget->testAttribute(Qt::WA_InputMethodEnabled) &&
                !(key != Qt::Key_Escape &&
                        (qobject_cast<QTextEdit*>(pWidget) ||
                                qobject_cast<QPlainTextEdit*>(pWidget)))) {
            QPointer<QWidget> pField(pWidget);
            QMetaObject::invokeMethod(
                    this,
                    [pField] {
                        if (pField && pField->hasFocus()) {
                            pField->clearFocus();
                        }
                    },
                    Qt::QueuedConnection);
        }
    } else if (event->type() == QEvent::MouseButtonPress ||
            event->type() == QEvent::TouchBegin) {
        // A press outside the focused text field ends text entry, so the OSK
        // hides. Without this, tapping a skin control leaves the field
        // focused, because almost none of them take focus. The test uses the
        // press position, not the target, because an ignored press is
        // re-filtered on each parent on its way up. The clear is queued behind
        // the press, so a press that moved focus into another field (which
        // keeps the OSK up) or into a view (which hides it) has already taken
        // focus, and the clear is skipped. An open popup (a completer list) is
        // left to close itself. A press inside the field asks for the OSK
        // again, since its own hide key can put it away while the field keeps
        // focus, and refocusing a focused field emits no focusChanged.
        auto* pTarget = qobject_cast<QWidget*>(obj);
        QWidget* pFocus = QApplication::focusWidget();
        const auto* pPointerEvent = static_cast<QPointerEvent*>(event);
        if (pTarget && pFocus && pTarget->window() == pFocus->window() &&
                isTextEntryWidget(pFocus) &&
                !QApplication::activePopupWidget() &&
                !pPointerEvent->points().isEmpty()) {
            const QPointF globalPos = pPointerEvent->points().first().globalPosition();
            if (pFocus->rect().contains(pFocus->mapFromGlobal(globalPos).toPoint())) {
#ifdef __LINUX__
                requestOnScreenKeyboard(true);
#endif
                return QMainWindow::eventFilter(obj, event);
            }
            QPointer<QWidget> pField(pFocus);
            QMetaObject::invokeMethod(
                    this,
                    [pField] {
                        if (pField && pField->hasFocus()) {
                            pField->clearFocus();
                        }
                    },
                    Qt::QueuedConnection);
        }
    } else if (event->type() == QEvent::ToolTip) {
        // always show tooltips in the preferences window
        QWidget* activeWindow = QApplication::activeWindow();
        if (activeWindow &&
                QLatin1String(activeWindow->metaObject()->className()) !=
                        "DlgPreferences") {
            // return true for no tool tips
            switch (m_toolTipsCfg) {
            case mixxx::preferences::Tooltips::OnlyInLibrary:
                if (dynamic_cast<WBaseWidget*>(obj) != nullptr) {
                    return true;
                }
                break;
            case mixxx::preferences::Tooltips::On:
                break;
            case mixxx::preferences::Tooltips::Off:
                return true;
            default:
                DEBUG_ASSERT(!"m_toolTipsCfg value unknown");
                return true;
            }
        }
    } else if (event->type() == QEvent::WindowStateChange) {
#ifndef __APPLE__
        if (windowState() == m_prevState) {
            // Ignore no-op. This happens if another window is raised above
            // MixxxMianWindow,  e.g. DlgPeferences. In such a case event->oldState()
            // will be Qt::WindowNoState which is wrong anyway, so there is nothing
            // to do internally.
            return QMainWindow::eventFilter(obj, event);
        }
        m_prevState = windowState();
#endif
        // Detect if we entered or quit fullscreen mode.
        QWindowStateChangeEvent* changeEvent =
                static_cast<QWindowStateChangeEvent*>(event);
        const bool wasFullScreen = changeEvent->oldState() & Qt::WindowFullScreen;
        const bool isFullScreenNow = windowState() & Qt::WindowFullScreen;
        if ((isFullScreenNow && !wasFullScreen) ||
                (!isFullScreenNow && wasFullScreen)) {
#ifdef __LINUX__
            // Fix for "No menu bar with ubuntu unity in full screen mode"
            // (issues #6072 and #6689). Before touching anything here, please
            // read those bugs.
            // Set this attribute instead of calling setNativeMenuBar(false),
            // see https://github.com/mixxxdj/mixxx/issues/11320
            if (m_supportsGlobalMenuBar) {
                QApplication::setAttribute(Qt::AA_DontUseNativeMenuBar, isFullScreenNow);
                createMenuBar();
                connectMenuBar();
            }
#endif

#ifndef __APPLE__
            slotUpdateMenuBarAltKeyConnection();
#endif

            // This will toggle the Fullscreen checkbox and hide the menubar if
            // we go fullscreen.
            // Skip this during startup or the launchimage will be shifted
            // up & down when the menu is shown menu and 'hidden'. The menu
            // will be updated when the skin finished loading.
            if (centralWidget() != m_pLaunchImage) {
                emit fullScreenChanged(isFullScreen());
            }
        }
    }
    // standard event processing
    return QMainWindow::eventFilter(obj, event);
}

void MixxxMainWindow::closeEvent(QCloseEvent *event) {
    // WARNING: We can receive a CloseEvent while only partially
    // initialized. This is because we call QApplication::processEvents to
    // render LaunchImage progress in the constructor.
    if (!confirmExit()) {
        event->ignore();
        return;
    }
    QMainWindow::closeEvent(event);
}

void MixxxMainWindow::checkDirectRendering() {
    // IF
    //  * A waveform viewer exists
    // AND
    //  * The waveform viewer is an OpenGL waveform viewer
    // AND
    //  * The waveform viewer does not have direct rendering enabled.
    // THEN
    //  * Warn user

    WaveformWidgetFactory* factory = WaveformWidgetFactory::instance();
    if (!factory) {
        return;
    }

    UserSettingsPointer pConfig = m_pCoreServices->getSettings();

    if (!factory->isOpenGlAvailable() && !factory->isOpenGlesAvailable() &&
        pConfig->getValueString(ConfigKey("[Direct Rendering]", "Warned")) != QString("yes")) {
        QMessageBox::warning(nullptr,
                tr("OpenGL Direct Rendering"),
                tr("Direct rendering is not enabled on your machine.<br><br>"
                   "This means that the waveform displays will be very<br>"
                   "<b>slow and may tax your CPU heavily</b>. Either update "
                   "your<br>"
                   "configuration to enable direct rendering, or disable<br>"
                   "the waveform displays in the Mixxx preferences by "
                   "selecting<br>"
                   "\"Empty\" as the waveform display in the 'Interface' "
                   "section."));
        pConfig->set(ConfigKey("[Direct Rendering]", "Warned"), QString("yes"));
    }
}

bool MixxxMainWindow::confirmExit() {
    // Bite DJ: dialog boxes are suppressed app-wide (MixxxApplication::
    // notify() auto-rejects every QDialog except DlgPreferences), so the
    // legacy "deck is playing" and "preferences still open" confirmations
    // would deadlock the close request. Exit unconditionally; the kiosk
    // session manager owns the window lifecycle.
    if (m_pPrefDlg && m_pPrefDlg->isVisible()) {
        m_pPrefDlg->close();
    }
    return true;
}

void MixxxMainWindow::initializationProgressUpdate(int progress, const QString& serviceName) {
    if (m_pLaunchImage) {
        m_pLaunchImage->progress(progress, serviceName);
    }
    qApp->processEvents();
}

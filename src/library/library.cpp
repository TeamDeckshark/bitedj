#include "library/library.h"

#include <QApplication>
#include <QDir>
#include <QMessageBox>
#include <QSqlQuery>

#include "control/controlobject.h"
#include "control/controlpushbutton.h"
#include "controllers/keyboard/keyboardeventfilter.h"
#include "library/analysis/analysisfeature.h"
#include "library/autodj/autodjfeature.h"
#include "library/banshee/bansheefeature.h"
#include "library/browse/browsefeature.h"
#include "library/dao/analysisdao.h"
#include "library/dao/fsanalysiscache.h"
#include "library/dao/fsanalysiswriter.h"
#include "library/dao/fscueoverridestore.h"
#include "library/dao/fsmetaoverridestore.h"
#include "library/queryutil.h"
#ifdef __ENGINEPRIME__
#include "library/export/libraryexporter.h"
#endif
#include "library/externaltrackcollection.h"
#include "library/itunes/itunesfeature.h"
#include "library/library_prefs.h"
#include "library/librarycolumncontrol.h"
#include "library/librarycontrol.h"
#include "library/libraryfeature.h"
#include "library/mixxxlibraryfeature.h"
#include "library/harmonicmatch.h"
#include "library/playedtracks.h"
#include "library/rekordbox/rekordboxfeature.h"
#include "library/rekordbox/rekordboxkeydisplay.h"
#include "library/rhythmbox/rhythmboxfeature.h"
#include "library/serato/seratofeature.h"
#include "library/sidebarmodel.h"
#include "library/trackcollection.h"
#include "library/trackcollectionmanager.h"
#include "library/trackmodel.h"
#include "library/trackset/crate/cratefeature.h"
#include "library/trackset/playlistfeature.h"
#include "library/trackset/setlogfeature.h"
#include "library/traktor/traktorfeature.h"
#include "library/waveformpreviewcache.h"
#include "mixer/playermanager.h"
#include "moc_library.cpp"
#include "notifications/notifications.h"
#include "preferences/keydetectionsettings.h"
#include "preferences/systemsettings.h"
#include "track/globaltrackcache.h"
#include "track/keyutils.h"
#include "track/track.h"
#include "track/trackref.h"
#include "util/assert.h"
#include "util/db/dbconnectionpooled.h"
#include "util/logger.h"
#include "util/sandbox.h"
#include "widget/wlibrary.h"
#include "widget/wlibrarysidebar.h"
#include "widget/wsearchlineedit.h"
#include "widget/wtracktableview.h"

namespace {

const mixxx::Logger kLogger("Library");

/// True when `path` is `root` itself or lives somewhere below it. Both are
/// cleaned first so a trailing slash on either side still matches, and the
/// separator check keeps "/media/usb1" from swallowing "/media/usb10".
bool isPathUnder(const QString& path, const QString& root) {
    if (path.isEmpty() || root.isEmpty()) {
        return false;
    }
    const QString cleanPath = QDir::cleanPath(path);
    const QString cleanRoot = QDir::cleanPath(root);
    return cleanPath == cleanRoot ||
            cleanPath.startsWith(cleanRoot + QLatin1Char('/'));
}

} // namespace

using namespace mixxx::library::prefs;

// This is the name which we use to register the WTrackTableView with the
// WLibrary
const QString Library::m_sTrackViewName = QString("WTrackTableView");

// The default row height of the library.
const int Library::kDefaultRowHeightPx = 20;

Library::Library(
        QObject* parent,
        UserSettingsPointer pConfig,
        mixxx::DbConnectionPoolPtr pDbConnectionPool,
        TrackCollectionManager* pTrackCollectionManager,
        PlayerManager* pPlayerManager,
        RecordingManager* pRecordingManager)
        : QObject(parent),
          m_pConfig(pConfig),
          m_pDbConnectionPool(std::move(pDbConnectionPool)),
          m_pTrackCollectionManager(pTrackCollectionManager),
          m_pSidebarModel(make_parented<SidebarModel>(this)),
          m_pLibraryControl(make_parented<LibraryControl>(this)),
          m_pLibraryColumnControl(make_parented<LibraryColumnControl>(pConfig, this)),
          m_pLibraryWidget(nullptr),
          m_pMixxxLibraryFeature(nullptr),
          m_pPlaylistFeature(nullptr),
          m_pCrateFeature(nullptr),
          m_pAnalysisFeature(nullptr) {
    qRegisterMetaType<LibraryRemovalType>("LibraryRemovalType");

    // Bite DJ: the waveforms the library's preview column shows. Parented to
    // this, so it goes, and stops its reading thread, with the library.
    new WaveformPreviewCache(pConfig, this);

    m_pKeyNotation.reset(
            new ControlObject(mixxx::library::prefs::kKeyNotationConfigKey));
    connect(m_pKeyNotation.data(),
            &ControlObject::valueChanged,
            this,
            &Library::slotKeyNotationChanged);

    m_pClearCachedWaveforms.reset(new ControlPushButton(
            ConfigKey(QStringLiteral("[Library]"),
                    QStringLiteral("clear_cached_waveforms"))));
    connect(m_pClearCachedWaveforms.data(),
            &ControlPushButton::valueChanged,
            this,
            &Library::slotClearCachedWaveforms);

    m_pResetPlayedTracks.reset(new ControlPushButton(
            ConfigKey(QStringLiteral("[Library]"),
                    QStringLiteral("reset_played_tracks"))));
    connect(m_pResetPlayedTracks.data(),
            &ControlPushButton::valueChanged,
            this,
            &Library::slotResetPlayedTracks);

    // Bite DJ: Settings -> Library -> Match. A four-state TOGGLE button so the
    // skin's tap-to-cycle PushButton walks OFF -> KEY -> ±1 -> ±2 and reads its
    // label off the state; see HarmonicMatch::Mode.
    m_pKeyMatch.reset(new ControlPushButton(
            mixxx::library::prefs::kKeyMatchConfigKey));
    m_pKeyMatch->setButtonMode(ControlPushButton::TOGGLE);
    m_pKeyMatch->setStates(HarmonicMatch::kModeCount);
    m_pKeyMatch->set(m_pConfig->getValue(
            mixxx::library::prefs::kKeyMatchConfigKey,
            static_cast<int>(HarmonicMatch::kModeDefault)));
    connect(m_pKeyMatch.data(),
            &ControlPushButton::valueChanged,
            this,
            &Library::slotKeyMatchChanged);
    // ControlObject::set() doesn't notify its owner, so apply the loaded value.
    slotKeyMatchChanged(m_pKeyMatch->get());

    // Bite DJ: Settings -> Library -> Key -> RB. On by default: the library
    // shows rekordbox's key for a track an export knows, as a deck on RB plays
    // it; see RekordboxKeyDisplay.
    m_pRekordboxKey.reset(new ControlPushButton(
            mixxx::library::prefs::kRekordboxKeyConfigKey));
    m_pRekordboxKey->setButtonMode(ControlPushButton::TOGGLE);
    m_pRekordboxKey->set(m_pConfig->getValue(
            mixxx::library::prefs::kRekordboxKeyConfigKey, true));
    connect(m_pRekordboxKey.data(),
            &ControlPushButton::valueChanged,
            this,
            &Library::slotRekordboxKeyChanged);
    slotRekordboxKeyChanged(m_pRekordboxKey->get());

    m_pClearCueOverrides.reset(new ControlPushButton(
            ConfigKey(QStringLiteral("[Library]"),
                    QStringLiteral("clear_cue_overrides"))));
    connect(m_pClearCueOverrides.data(),
            &ControlPushButton::valueChanged,
            this,
            &Library::slotClearCueOverrides);

    m_pClearMetaOverrides.reset(new ControlPushButton(
            ConfigKey(QStringLiteral("[Library]"),
                    QStringLiteral("clear_meta_overrides"))));
    connect(m_pClearMetaOverrides.data(),
            &ControlPushButton::valueChanged,
            this,
            &Library::slotClearMetaOverrides);

    connect(m_pTrackCollectionManager,
            &TrackCollectionManager::libraryScanFinished,
            this,
            &Library::slotRefreshLibraryModels);

    // Bite DJ: react to an eject before the features do (they connect to
    // mountEjected from their constructors, i.e. after this) so the view is
    // dismissed while its model still knows which device it was reading.
    connect(this,
            &Library::mountEjected,
            this,
            &Library::slotMountEjected);

    // TODO(rryan) -- turn this construction / adding of features into a static
    // method or something -- CreateDefaultLibrary
    m_pMixxxLibraryFeature = new MixxxLibraryFeature(
            this,
            m_pConfig);
    addFeature(m_pMixxxLibraryFeature);
#ifdef __ENGINEPRIME__
    connect(m_pMixxxLibraryFeature,
            &MixxxLibraryFeature::exportLibrary,
            this,
            &Library::exportLibrary,
            Qt::DirectConnection /* signal-to-signal */);
#endif

    addFeature(new AutoDJFeature(this, m_pConfig, pPlayerManager));

    m_pPlaylistFeature = new PlaylistFeature(this, UserSettingsPointer(m_pConfig));
    addFeature(m_pPlaylistFeature);

    m_pCrateFeature = new CrateFeature(this, m_pConfig);
    addFeature(m_pCrateFeature);
#ifdef __ENGINEPRIME__
    connect(m_pCrateFeature,
            &CrateFeature::exportAllCrates,
            this,
            &Library::exportLibrary, // signal-to-signal
            Qt::DirectConnection);
    connect(m_pCrateFeature,
            &CrateFeature::exportCrate,
            this,
            &Library::exportCrate, // signal-to-signal
            Qt::DirectConnection);
#endif

    m_pBrowseFeature = new BrowseFeature(
            this, m_pConfig, pRecordingManager);
    connect(m_pBrowseFeature,
            &BrowseFeature::scanLibrary,
            m_pTrackCollectionManager,
            &TrackCollectionManager::startLibraryScan);
    connect(m_pTrackCollectionManager,
            &TrackCollectionManager::libraryScanStarted,
            m_pBrowseFeature,
            &BrowseFeature::slotLibraryScanStarted);
    connect(m_pTrackCollectionManager,
            &TrackCollectionManager::libraryScanFinished,
            m_pBrowseFeature,
            &BrowseFeature::slotLibraryScanFinished);
    addFeature(m_pBrowseFeature);

    // Bite DJ: no "Recordings" sidebar entry. Recording is started and stopped
    // per drive from the Settings tab and lands in <mount>/Recordings, which
    // the Computer browser reaches like any other folder on the stick.

    addFeature(new SetlogFeature(this, UserSettingsPointer(m_pConfig)));

    m_pAnalysisFeature = new AnalysisFeature(this, m_pConfig);
    connect(m_pPlaylistFeature,
            &PlaylistFeature::analyzeTracks,
            m_pAnalysisFeature,
            &AnalysisFeature::analyzeTracks);
    connect(m_pCrateFeature,
            &CrateFeature::analyzeTracks,
            m_pAnalysisFeature,
            &AnalysisFeature::analyzeTracks);
    connect(this,
            &Library::analyzeTracks,
            m_pAnalysisFeature,
            &AnalysisFeature::analyzeTracks);
    addFeature(m_pAnalysisFeature);
    // Suspend a batch analysis while an ad-hoc analysis of
    // loaded tracks is in progress and resume it afterwards.
    connect(pPlayerManager,
            &PlayerManager::trackAnalyzerProgress,
            this,
            &Library::onPlayerManagerTrackAnalyzerProgress);
    connect(pPlayerManager,
            &PlayerManager::trackAnalyzerIdle,
            this,
            &Library::onPlayerManagerTrackAnalyzerIdle);
    connect(m_pAnalysisFeature,
            &AnalysisFeature::trackProgress,
            this,
            &Library::onTrackAnalyzerProgress);

    // iTunes and Rhythmbox should be last until we no longer have an obnoxious
    // messagebox popup when you select them. (This forces you to reach for your
    // mouse or keyboard if you're using MIDI control and you scroll through them...)
    if (RhythmboxFeature::isSupported() &&
            m_pConfig->getValue(
                    ConfigKey(kConfigGroup, "ShowRhythmboxLibrary"), true)) {
        addFeature(new RhythmboxFeature(this, m_pConfig));
    }
    if (m_pConfig->getValue(
                ConfigKey(kConfigGroup, "ShowBansheeLibrary"), true)) {
        BansheeFeature::prepareDbPath(m_pConfig);
        if (BansheeFeature::isSupported()) {
            addFeature(new BansheeFeature(this, m_pConfig));
        }
    }
    if (ITunesFeature::isSupported() &&
            m_pConfig->getValue(
                    ConfigKey(kConfigGroup, "ShowITunesLibrary"), true)) {
        addFeature(new ITunesFeature(this, m_pConfig));
    }
    if (TraktorFeature::isSupported() &&
            m_pConfig->getValue(
                    ConfigKey(kConfigGroup, "ShowTraktorLibrary"), true)) {
        addFeature(new TraktorFeature(this, m_pConfig));
    }

    // Bite DJ: the Rekordbox and Serato features register hidden
    // (isSidebarVisibleByDefault() == false) and only surface their sidebar
    // entry while a device carrying the respective library is mounted. Each
    // feature runs its own background enumeration poll and emits
    // requestSidebarVisibility as devices come and go.
    if (m_pConfig->getValue(
                ConfigKey(kConfigGroup, "ShowRekordboxLibrary"), true)) {
        addFeature(new RekordboxFeature(this, m_pConfig));
    }

    if (m_pConfig->getValue(
                ConfigKey(kConfigGroup, "ShowSeratoLibrary"), true)) {
        addFeature(new SeratoFeature(this, m_pConfig));
    }

    for (const auto& externalTrackCollection : m_pTrackCollectionManager->externalCollections()) {
        auto* feature = externalTrackCollection->newLibraryFeature(this, m_pConfig);
        if (feature) {
            kLogger.info() << "Adding library feature for"
                           << externalTrackCollection->name();
            addFeature(feature);
        } else {
            kLogger.info() << "Library feature for"
                           << externalTrackCollection->name()
                           << "is not available";
        }
    }

    // On startup we need to check if all of the user's library folders are
    // accessible to us. If the user is using a database from <1.12.0 with
    // sandboxing then we will need them to give us permission.
    const auto rootDirs = m_pTrackCollectionManager->internalCollection()->loadRootDirs();
    for (mixxx::FileInfo dirInfo : rootDirs) {
        if (!dirInfo.exists() || !dirInfo.isDir()) {
            kLogger.warning()
                    << "Skipping access check for missing or invalid directory"
                    << dirInfo;
            continue;
        }
        if (Sandbox::askForAccess(&dirInfo)) {
            kLogger.info()
                    << "Access to directory"
                    << dirInfo
                    << "from sandbox granted";
        } else {
            kLogger.warning()
                    << "Access to directory"
                    << dirInfo
                    << "from sandbox denied";
        }
    }

    m_iTrackTableRowHeight = m_pConfig->getValue(
            ConfigKey(kConfigGroup, "RowHeight"), kDefaultRowHeightPx);
    QString fontStr =
            m_pConfig->getValueString(ConfigKey(kConfigGroup, "Font"));
    if (!fontStr.isEmpty()) {
        m_trackTableFont.fromString(fontStr);
    } else {
        m_trackTableFont = QApplication::font();
    }

    m_editMetadataSelectedClick = m_pConfig->getValue(
            kEditMetadataSelectedClickConfigKey,
            kEditMetadataSelectedClickDefault);
}

Library::~Library() = default;

TrackCollectionManager* Library::trackCollectionManager() const {
    // Cannot be implemented inline due to forward declarations
    return m_pTrackCollectionManager;
}

namespace {
class TrackAnalysisSchedulerEnvironmentImpl final : public TrackAnalysisSchedulerEnvironment {
  public:
    explicit TrackAnalysisSchedulerEnvironmentImpl(const Library* pLibrary)
            : m_pLibrary(pLibrary) {
        DEBUG_ASSERT(m_pLibrary);
    }
    ~TrackAnalysisSchedulerEnvironmentImpl() final = default;

    TrackPointer loadTrackById(TrackId trackId) const final {
        return m_pLibrary->trackCollectionManager()->getTrackById(trackId);
    }

  private:
    // TODO: Use std::shared_ptr or std::weak_ptr instead of a plain pointer?
    const Library* const m_pLibrary;
};
} // namespace

TrackAnalysisScheduler::Pointer Library::createTrackAnalysisScheduler(
        int numWorkerThreads,
        AnalyzerModeFlags modeFlags) const {
    return TrackAnalysisScheduler::createInstance(
            std::make_unique<const TrackAnalysisSchedulerEnvironmentImpl>(this),
            numWorkerThreads,
            m_pDbConnectionPool,
            m_pConfig,
            modeFlags);
}

void Library::stopPendingTasks() {
    if (m_pAnalysisFeature) {
        m_pAnalysisFeature->stopAnalysis();
    }
    m_pBrowseFeature->releaseBrowseThread();
}

void Library::bindSearchboxWidget(WSearchLineEdit* pSearchboxWidget) {
    connect(pSearchboxWidget,
            &WSearchLineEdit::search,
            this,
            &Library::search);
    connect(this,
            &Library::disableSearch,
            pSearchboxWidget,
            &WSearchLineEdit::slotDisableSearch);
    connect(this,
            &Library::restoreSearch,
            pSearchboxWidget,
            &WSearchLineEdit::slotRestoreSearch);
    connect(this,
            &Library::setTrackTableFont,
            pSearchboxWidget,
            &WSearchLineEdit::slotSetFont);
    emit setTrackTableFont(m_trackTableFont);
    m_pLibraryControl->bindSearchboxWidget(pSearchboxWidget);
    connect(pSearchboxWidget,
            &WSearchLineEdit::setLibraryFocus,
            m_pLibraryControl,
            &LibraryControl::setLibraryFocus);
}

void Library::updateActiveLeafLoading() {
    const bool loading = m_activeLeafIndex.isValid() &&
            m_activeLeafIndex.data(SidebarModel::LoadingRole).toBool();
    if (loading == m_activeLeafLoading) {
        return;
    }
    m_activeLeafLoading = loading;
    emit sidebarLeafItemLoading(loading);
}

void Library::bindSidebarWidget(WLibrarySidebar* pSidebarWidget) {
    m_pLibraryControl->bindSidebarWidget(pSidebarWidget);

    // Setup the sources view
    pSidebarWidget->setModel(m_pSidebarModel);
    connect(m_pSidebarModel,
            &SidebarModel::selectIndex,
            pSidebarWidget,
            &WLibrarySidebar::selectIndex);
    connect(pSidebarWidget,
            &WLibrarySidebar::pressed,
            m_pSidebarModel,
            &SidebarModel::pressed);
    connect(pSidebarWidget,
            &WLibrarySidebar::clicked,
            m_pSidebarModel,
            &SidebarModel::clicked);
    connect(pSidebarWidget,
            &WLibrarySidebar::leafItemActivated,
            this,
            &Library::sidebarLeafItemActivated);
    // The breadcrumb's spinner follows the item it names: the feature marks
    // it loading (and done) through the sidebar model, whose changes are all
    // that is watched here.
    connect(pSidebarWidget,
            &WLibrarySidebar::leafIndexActivated,
            this,
            [this](const QModelIndex& index) {
                m_activeLeafIndex = QPersistentModelIndex(index);
                updateActiveLeafLoading();
            });
    connect(m_pSidebarModel,
            &QAbstractItemModel::dataChanged,
            this,
            &Library::updateActiveLeafLoading);
    connect(m_pSidebarModel,
            &QAbstractItemModel::rowsRemoved,
            this,
            &Library::updateActiveLeafLoading);
    connect(m_pSidebarModel,
            &QAbstractItemModel::modelReset,
            this,
            &Library::updateActiveLeafLoading);
    // Lazy model: Let triangle symbol increment the model
    connect(pSidebarWidget,
            &WLibrarySidebar::expanded,
            m_pSidebarModel,
            &SidebarModel::doubleClicked);

    connect(pSidebarWidget,
            &WLibrarySidebar::rightClicked,
            m_pSidebarModel,
            &SidebarModel::rightClicked);
    connect(pSidebarWidget,
            &WLibrarySidebar::renameItem,
            m_pSidebarModel,
            &SidebarModel::renameItem);
    connect(pSidebarWidget,
            &WLibrarySidebar::deleteItem,
            m_pSidebarModel,
            &SidebarModel::deleteItem);

    connect(pSidebarWidget,
            &WLibrarySidebar::setLibraryFocus,
            m_pLibraryControl,
            &LibraryControl::setLibraryFocus);

    pSidebarWidget->slotSetFont(m_trackTableFont);
    connect(this,
            &Library::setTrackTableFont,
            pSidebarWidget,
            &WLibrarySidebar::slotSetFont);

    for (const auto& feature : std::as_const(m_features)) {
        feature->bindSidebarWidget(pSidebarWidget);
    }
}

void Library::bindLibraryWidget(
        WLibrary* pLibraryWidget, KeyboardEventFilter* pKeyboard) {
    m_pLibraryWidget = pLibraryWidget;
    WTrackTableView* pTrackTableView = new WTrackTableView(m_pLibraryWidget,
            m_pConfig,
            this,
            m_pLibraryWidget->getTrackTableBackgroundColorOpacity());
    pTrackTableView->installEventFilter(pKeyboard);
    connect(this,
            &Library::showTrackModel,
            pTrackTableView,
            &WTrackTableView::loadTrackModel);
    connect(this,
            &Library::pasteFromSidebar,
            m_pLibraryWidget,
            &WLibrary::pasteFromSidebar);
    connect(pTrackTableView,
            &WTrackTableView::loadTrack,
            this,
            &Library::slotLoadTrack);
    connect(pTrackTableView,
            &WTrackTableView::loadTrackToPlayer,
            this,
            &Library::slotLoadTrackToPlayer);
    m_pLibraryWidget->registerView(m_sTrackViewName, pTrackTableView);

    connect(m_pLibraryWidget,
            &WLibrary::setLibraryFocus,
            m_pLibraryControl,
            &LibraryControl::setLibraryFocus);
    connect(this,
            &Library::switchToView,
            m_pLibraryWidget,
            &WLibrary::switchToView);
    connect(this,
            &Library::saveModelState,
            pTrackTableView,
            &WTrackTableView::slotSaveCurrentViewState);
    connect(this,
            &Library::restoreModelState,
            pTrackTableView,
            &WTrackTableView::slotRestoreCurrentViewState);
    connect(this,
            &Library::selectTrack,
            m_pLibraryWidget,
            &WLibrary::slotSelectTrackInActiveTrackView);
    connect(pTrackTableView,
            &WTrackTableView::trackSelected,
            this,
            &Library::trackSelected);
    connect(pTrackTableView,
            &WTrackTableView::relatedTrackSearchesChanged,
            this,
            &Library::relatedTrackSearchesChanged);

    connect(this,
            &Library::setTrackTableFont,
            pTrackTableView,
            &WTrackTableView::setTrackTableFont);
    connect(this,
            &Library::setTrackTableRowHeight,
            pTrackTableView,
            &WTrackTableView::setTrackTableRowHeight);
    connect(this,
            &Library::setSelectedClick,
            pTrackTableView,
            &WTrackTableView::setSelectedClick);

    m_pLibraryControl->bindLibraryWidget(m_pLibraryWidget, pKeyboard);

    connect(m_pLibraryControl,
            &LibraryControl::showHideTrackMenu,
            pTrackTableView,
            &WTrackTableView::slotShowHideTrackMenu);
    connect(pTrackTableView,
            &WTrackTableView::trackMenuVisible,
            m_pLibraryControl,
            &LibraryControl::slotUpdateTrackMenuControl);

    for (const auto& feature : std::as_const(m_features)) {
        feature->bindLibraryWidget(m_pLibraryWidget, pKeyboard);
    }

    // Set the current font and row height on all the WTrackTableViews that were
    // just connected to us.
    emit setTrackTableFont(m_trackTableFont);
    emit setTrackTableRowHeight(m_iTrackTableRowHeight);
    emit setSelectedClick(m_editMetadataSelectedClick);
}

void Library::addFeature(LibraryFeature* feature) {
    VERIFY_OR_DEBUG_ASSERT(feature) {
        return;
    }
    m_features.push_back(feature);
    m_pSidebarModel->addLibraryFeature(feature);
    connect(feature,
            &LibraryFeature::pasteFromSidebar,
            this,
            &Library::pasteFromSidebar);
    connect(feature,
            &LibraryFeature::showTrackModel,
            this,
            &Library::slotShowTrackModel);
    connect(feature,
            &LibraryFeature::switchToView,
            this,
            &Library::slotSwitchToView);
    connect(feature,
            &LibraryFeature::loadTrack,
            this,
            &Library::slotLoadTrack);
    connect(feature,
            &LibraryFeature::loadTrackToPlayer,
            this,
            &Library::slotLoadTrackToPlayer);
    connect(feature,
            &LibraryFeature::restoreSearch,
            this,
            &Library::restoreSearch); // forward signal
    connect(feature,
            &LibraryFeature::disableSearch,
            this,
            &Library::disableSearch); // forward signal
    connect(feature,
            &LibraryFeature::enableCoverArtDisplay,
            this,
            &Library::enableCoverArtDisplay);
    connect(feature,
            &LibraryFeature::trackSelected,
            this,
            &Library::trackSelected);
    connect(feature,
            &LibraryFeature::saveModelState,
            this,
            &Library::saveModelState);
    connect(feature,
            &LibraryFeature::restoreModelState,
            this,
            &Library::restoreModelState);
}

void Library::onPlayerManagerTrackAnalyzerProgress(
        TrackId /*trackId*/, AnalyzerProgress /*analyzerProgress*/) {
    if (m_pAnalysisFeature) {
        m_pAnalysisFeature->suspendAnalysis();
    }
}

void Library::onPlayerManagerTrackAnalyzerIdle() {
    if (m_pAnalysisFeature) {
        m_pAnalysisFeature->resumeAnalysis();
    }
}

void Library::slotMountEjected(const QString& mountPoint) {
    if (!m_pLibraryWidget || !m_pLibraryWidget->currentWidget()) {
        return;
    }
    WTrackTableView* pTrackTableView = m_pLibraryWidget->getCurrentTrackTableView();
    if (!pTrackTableView) {
        return;
    }
    auto* pTrackModel = dynamic_cast<TrackModel*>(pTrackTableView->model());
    if (!pTrackModel ||
            !isPathUnder(pTrackModel->backingLocation(), mountPoint)) {
        // Either the view isn't reading from disk at all (the internal
        // library, a crate) or it belongs to a device that is still mounted.
        return;
    }

    kLogger.info() << "Closing library view backed by ejected mount" << mountPoint;

    // Stop a directory listing that is still walking the dead mount; for the
    // browse model this also empties the table.
    pTrackModel->maybeStopModelPopulation();

    // Pop back to the sidebar browser. The skin binds both panes to
    // [Sidebar],sidebar_visible and LibraryControl focuses the sidebar as soon
    // as it is shown, so the DJ lands on the device list ready to pick
    // another playlist instead of staring at rows that can no longer load.
    ControlObject::set(ConfigKey(QStringLiteral("[Sidebar]"),
                               QStringLiteral("sidebar_visible")),
            1);
}

void Library::slotShowTrackModel(QAbstractItemModel* model) {
    // qDebug() << "Library::slotShowTrackModel" << model;
    TrackModel* trackModel = dynamic_cast<TrackModel*>(model);
    VERIFY_OR_DEBUG_ASSERT(trackModel) {
        return;
    }
    emit showTrackModel(model);
    emit switchToView(m_sTrackViewName);
    emit restoreSearch(trackModel->currentSearch());
}

void Library::slotSwitchToView(const QString& view) {
    // qDebug() << "Library::slotSwitchToView" << view;
    emit switchToView(view);
}

void Library::slotLoadTrack(TrackPointer pTrack) {
    emit loadTrack(pTrack);
}

void Library::slotLoadLocationToPlayer(const QString& location, const QString& group, bool play) {
    auto trackRef = TrackRef::fromFilePath(location);
    TrackPointer pTrack = m_pTrackCollectionManager->getOrAddTrack(trackRef);
    if (pTrack) {
        emit loadTrackToPlayer(pTrack, group, play);
    }
}

void Library::slotLoadTrackToPlayer(
        TrackPointer pTrack, const QString& group, bool play) {
    emit loadTrackToPlayer(pTrack, group, play);
}

void Library::slotRefreshLibraryModels() {
    m_pMixxxLibraryFeature->refreshLibraryModels();
    m_pAnalysisFeature->refreshLibraryModels();
}

void Library::slotCreatePlaylist() {
    m_pPlaylistFeature->slotCreatePlaylist();
}

void Library::slotCreateCrate() {
    m_pCrateFeature->slotCreateCrate();
}

void Library::onSkinLoadFinished() {
    // Enable the default selection when a new skin is loaded.
    m_pSidebarModel->activateDefaultSelection();
}

bool Library::requestAddDir(const QString& dir) {
    // We only call this method if the user has picked a new directory via a
    // file dialog. This means the system sandboxer (if we are sandboxed) has
    // granted us permission to this folder. Create a security bookmark while we
    // have permission so that we can access the folder on future runs. We need
    // to canonicalize the path so we first wrap the directory string with a
    // QDir.
    QDir directory(dir);
    Sandbox::createSecurityTokenForDir(directory);

    DirectoryDAO::AddResult result =
            m_pTrackCollectionManager->addDirectory(mixxx::FileInfo(dir));
    QString error;
    switch (result) {
    case DirectoryDAO::AddResult::Ok:
        break;
    case DirectoryDAO::AddResult::AlreadyWatching:
        error = tr("This or a parent directory is already in your library.");
        break;
    case DirectoryDAO::AddResult::InvalidOrMissingDirectory:
        error = tr(
                "This or a listed directory does not exist or is inaccessible.\n"
                "Aborting the operation to avoid library inconsistencies");
        break;
    case DirectoryDAO::AddResult::UnreadableDirectory:
        error = tr(
                "This directory can not be read.");
        break;
    case DirectoryDAO::AddResult::SqlError:
        error = tr(
                "An unknown error occurred.\n"
                "Aborting the operation to avoid library inconsistencies");
        break;
    default:
        return false;
    }
    if (!error.isEmpty()) {
        QMessageBox::information(nullptr,
                tr("Can't add Directory to Library"),
                tr("Could not add <b>%1</b> to your library.\n\n%2")
                        .arg(directory.absolutePath(), error));
        return false;
    }

    return true;
}

bool Library::requestRemoveDir(const QString& dir, LibraryRemovalType removalType) {
    // Remove the directory from the directory list.
    DirectoryDAO::RemoveResult result =
            m_pTrackCollectionManager->removeDirectory(mixxx::FileInfo(dir));
    if (result != DirectoryDAO::RemoveResult::Ok) {
        switch (result) {
        case DirectoryDAO::RemoveResult::NotFound:
        case DirectoryDAO::RemoveResult::SqlError:
            QMessageBox::information(nullptr,
                    tr("Can't remove Directory from Library"),
                    tr("An unknown error occurred."));
            break;
        default:
            DEBUG_ASSERT(!"unreachable");
        }
        return false;
    }

    switch (removalType) {
    case LibraryRemovalType::KeepTracks:
        break;
    case LibraryRemovalType::HideTracks:
        // Mark all tracks in this directory as deleted but DON'T purge them
        // in case the user re-adds them manually.
        m_pTrackCollectionManager->hideAllTracks(dir);
        break;
    case LibraryRemovalType::PurgeTracks:
        // The user requested that we purge all metadata.
        m_pTrackCollectionManager->purgeAllTracks(dir);
        break;
    default:
        DEBUG_ASSERT(!"unreachable");
    }

    return true;
}

bool Library::requestRelocateDir(const QString& oldDir, const QString& newDir) {
    DirectoryDAO::RelocateResult result =
            m_pTrackCollectionManager->relocateDirectory(oldDir, newDir);
    if (result == DirectoryDAO::RelocateResult::Ok) {
        return true;
    }

    QString error;
    switch (result) {
    case DirectoryDAO::RelocateResult::InvalidOrMissingDirectory:
        error = tr(
                "This directory does not exist or is inaccessible.");
        break;
    case DirectoryDAO::RelocateResult::UnreadableDirectory:
        error = tr(
                "This directory can not be read.");
        break;
    default:
        DEBUG_ASSERT(!"unreachable");
    }
    if (!error.isEmpty()) {
        QMessageBox::information(nullptr,
                tr("Relink Directory"),
                tr("Could not relink <b>%1</b> to <b>%2</b>.\n\n%3")
                        .arg(oldDir, newDir, error));
    }
    return false;
}

void Library::setFont(const QFont& font) {
    QFontMetrics currMetrics(m_trackTableFont);
    QFontMetrics newMetrics(font);
    double currFontHeight = currMetrics.height();
    double newFontHeight = newMetrics.height();

    m_trackTableFont = font;
    emit setTrackTableFont(font);

    // adapt the previous font height/row height ratio
    int scaledRowHeight = static_cast<int>(std::round(
            (newFontHeight / currFontHeight) * m_iTrackTableRowHeight));
    setRowHeight(scaledRowHeight);
}

void Library::setRowHeight(int rowHeight) {
    m_iTrackTableRowHeight = rowHeight;
    emit setTrackTableRowHeight(rowHeight);
}

void Library::setEditMetadataSelectedClick(bool enabled) {
    m_editMetadataSelectedClick = enabled;
    emit setSelectedClick(enabled);
}

void Library::searchTracksInCollection(const QString& query) {
    VERIFY_OR_DEBUG_ASSERT(m_pMixxxLibraryFeature) {
        return;
    }
    m_pMixxxLibraryFeature->searchAndActivate(query);
    emit switchToView(m_sTrackViewName);
    m_pSidebarModel->activateDefaultSelection();
}

void Library::searchInCurrentView(const QString& query) {
    // The search box takes the text without searching (restoreSearch blocks
    // its signals), and the view gets the search directly: the same pair of
    // steps a view switch makes, minus the switch.
    emit restoreSearch(query);
    emit search(query);
}

#ifdef __ENGINEPRIME__
std::unique_ptr<mixxx::LibraryExporter> Library::makeLibraryExporter(
        QWidget* parent) {
    return std::make_unique<mixxx::LibraryExporter>(
            parent, m_pConfig, m_pTrackCollectionManager);
}
#endif

bool Library::isTrackIdInCurrentLibraryView(const TrackId& trackId) {
    VERIFY_OR_DEBUG_ASSERT(trackId.isValid()) {
        return false;
    }
    if (m_pLibraryWidget) {
        return m_pLibraryWidget->isTrackInCurrentView(trackId);
    } else {
        return false;
    }
}

void Library::slotSaveCurrentViewState() const {
    if (m_pLibraryWidget) {
        return m_pLibraryWidget->saveCurrentViewState();
    }
}

void Library::slotRestoreCurrentViewState() const {
    if (m_pLibraryWidget) {
        return m_pLibraryWidget->restoreCurrentViewState();
    }
}

void Library::slotKeyNotationChanged(double value) {
    const auto notationType =
            static_cast<KeyUtils::KeyNotation>(static_cast<int>(value));
    QString notationName;
    switch (notationType) {
    case KeyUtils::KeyNotation::OpenKey:
        notationName = KEY_NOTATION_OPEN_KEY;
        break;
    case KeyUtils::KeyNotation::Lancelot:
        notationName = KEY_NOTATION_LANCELOT;
        break;
    case KeyUtils::KeyNotation::Traditional:
        notationName = KEY_NOTATION_TRADITIONAL;
        break;
    case KeyUtils::KeyNotation::OpenKeyAndTraditional:
        notationName = KEY_NOTATION_OPEN_KEY_AND_TRADITIONAL;
        break;
    case KeyUtils::KeyNotation::LancelotAndTraditional:
        notationName = KEY_NOTATION_LANCELOT_AND_TRADITIONAL;
        break;
    case KeyUtils::KeyNotation::Custom:
        notationName = KEY_NOTATION_CUSTOM;
        break;
    default:
        return;
    }
    KeyDetectionSettings(m_pConfig).setKeyNotation(notationName);

    // Bite DJ: also refresh KeyUtils::s_notation so the library Key column
    // (which renders via single-arg KeyUtils::keyToString → s_notation) picks
    // up the change without re-opening DlgPrefKey. Custom notation can't be
    // reconstructed from notationType alone; DlgPrefKey remains the only path
    // that writes it.
    if (notationType != KeyUtils::KeyNotation::Custom) {
        QMap<mixxx::track::io::key::ChromaticKey, QString> notation;
        for (int i = static_cast<int>(mixxx::track::io::key::C_MAJOR);
                i <= static_cast<int>(mixxx::track::io::key::B_MINOR);
                ++i) {
            const auto key =
                    static_cast<mixxx::track::io::key::ChromaticKey>(i);
            notation[key] = KeyUtils::keyToString(key, notationType);
        }
        KeyUtils::setNotation(notation);
    }
}

void Library::slotClearCachedWaveforms(double value) {
    if (value <= 0) {
        return;
    }
    AnalysisDao analysisDao(m_pConfig);
    QSqlDatabase dbConnection = mixxx::DbConnectionPooled(m_pDbConnectionPool);
    analysisDao.deleteAnalysesByType(dbConnection, AnalysisDao::TYPE_WAVEFORM);
    analysisDao.deleteAnalysesByType(dbConnection, AnalysisDao::TYPE_WAVESUMMARY);

    QSqlQuery query(dbConnection);
    // bpm_lock=0 mirrors the right-click "Clear BPM and Beatgrid" menu, which
    // skips locked tracks via Track::trySetBeats.
    query.prepare(QStringLiteral(
            "UPDATE library SET bpm=0, beats=NULL, beats_version='', "
            "beats_sub_version='' WHERE bpm_lock=0"));
    if (!query.exec()) {
        LOG_FAILED_QUERY(query) << "couldn't clear bpm/beats";
    }
    query.prepare(QStringLiteral(
            "UPDATE library SET key='', key_id=0, keys=NULL, "
            "keys_version='', keys_sub_version=''"));
    if (!query.exec()) {
        LOG_FAILED_QUERY(query) << "couldn't clear keys";
    }
    query.prepare(QStringLiteral(
            "UPDATE library SET replaygain=0, replaygain_peak=-1"));
    if (!query.exec()) {
        LOG_FAILED_QUERY(query) << "couldn't clear replaygain";
    }

    // The analysis cache normally lives on the track's own drive
    // (FsAnalysisCache), not in the home dir — wipe it on every connected USB
    // drive too.
    int clearedDrives = 0;
    bool driveErrors = false;
    if (SystemSettings* pSystemSettings = SystemSettings::tryInstance()) {
        const QStringList mountPoints = pSystemSettings->usbMountPoints();
        for (const QString& mountPoint : mountPoints) {
            // A save still queued for the drive would otherwise land after the
            // wipe and bring back the analysis that was just cleared.
            FsAnalysisWriter::flushFilesystem(mountPoint);
            if (FsAnalysisCache::clearFilesystemCache(mountPoint)) {
                ++clearedDrives;
            } else {
                driveErrors = true;
            }
        }
    }

    if (Notifications* pNotifications = Notifications::tryInstance()) {
        if (driveErrors) {
            pNotifications->publish(
                    tr("Analysis cache cleared, but some USB drive caches "
                       "could not be deleted"),
                    Notifications::Severity::Warning);
        } else if (clearedDrives > 0) {
            pNotifications->publish(
                    tr("Analysis cache cleared, including %n USB drive(s)",
                            nullptr,
                            clearedDrives),
                    Notifications::Severity::Info);
        } else {
            pNotifications->publish(tr("Analysis cache cleared"),
                    Notifications::Severity::Info);
        }
    }
    kLogger.info() << "Cleared cached waveforms and analysis data on"
                   << clearedDrives << "USB drive(s)";
}

void Library::slotClearCueOverrides(double value) {
    if (value <= 0) {
        return;
    }

    // The overrides live on the drives themselves, one store per filesystem,
    // so "globally" means every drive that is connected right now.
    int clearedDrives = 0;
    bool driveErrors = false;
    if (SystemSettings* pSystemSettings = SystemSettings::tryInstance()) {
        const QStringList mountPoints = pSystemSettings->usbMountPoints();
        for (const QString& mountPoint : mountPoints) {
            if (FsCueOverrideStore::clearFilesystemOverrides(mountPoint)) {
                ++clearedDrives;
            } else {
                driveErrors = true;
            }
        }
    }
    // A track that is still loaded must not write its cues back out and
    // re-create the override we just deleted. Suppress that before touching
    // any of them below, so the edit those removals amount to cannot be
    // flushed by a save that lands in between.
    FsCueOverrideStore::suppressPendingSaves();

    // Clearing the overrides has to show on the decks too, not just on the
    // drive: put every track that is still loaded back to the cues its source
    // library exported, so its pads and waveform markers agree with what the
    // drive now holds. Tracks are reached through the cache only, so nothing is
    // re-read from the drive.
    //
    // Only the tracks that actually carried an override are touched, and each
    // is restored to the cue set captured before that override was applied
    // rather than emptied: what is being cleared is the DJ's own edits, not the
    // rekordbox ANLZ / Serato marker cues underneath them. Blanking would be
    // permanent for a Serato track — its markers are imported from the file's
    // tags once, after which the library database is authoritative and no
    // reload brings them back.
    int clearedTracks = 0;
    const QStringList overriddenLocations = FsCueOverrideStore::overriddenLocations();
    for (const QString& location : overriddenLocations) {
        const TrackPointer pTrack = GlobalTrackCacheLocker().lookupTrackByRef(
                TrackRef::fromFilePath(location));
        if (!pTrack) {
            // Not loaded anymore; its override is gone from the drive and the
            // next load starts from the source library.
            continue;
        }
        if (FsCueOverrideStore::restoreImportedCues(pTrack.get())) {
            ++clearedTracks;
        }
    }

    if (Notifications* pNotifications = Notifications::tryInstance()) {
        if (driveErrors) {
            pNotifications->publish(
                    tr("Cue overrides cleared, but some USB drives could not "
                       "be written to"),
                    Notifications::Severity::Warning);
        } else if (clearedDrives > 0) {
            pNotifications->publish(
                    tr("Cue overrides cleared on %n USB drive(s)",
                            nullptr,
                            clearedDrives),
                    Notifications::Severity::Info);
        } else {
            pNotifications->publish(tr("No USB drives to clear cue overrides from"),
                    Notifications::Severity::Info);
        }
    }
    kLogger.info() << "Cleared Bite DJ cue overrides on" << clearedDrives
                   << "USB drive(s) and on" << clearedTracks << "loaded track(s)";
}

void Library::slotClearMetaOverrides(double value) {
    if (value <= 0) {
        return;
    }

    // Same shape as the cue overrides above: the ratings live on the drives
    // themselves, one store per filesystem, so "globally" means every drive
    // that is connected right now.
    int clearedDrives = 0;
    bool driveErrors = false;
    if (SystemSettings* pSystemSettings = SystemSettings::tryInstance()) {
        const QStringList mountPoints = pSystemSettings->usbMountPoints();
        for (const QString& mountPoint : mountPoints) {
            if (FsMetaOverrideStore::clearFilesystemOverrides(mountPoint)) {
                ++clearedDrives;
            } else {
                driveErrors = true;
            }
        }
    }
    // A track that is still loaded must not write its rating back out and
    // re-create the override we just deleted.
    FsMetaOverrideStore::suppressPendingSaves();

    // Put every track that is still loaded back to the rating its source
    // library exported, so the decks and the library views agree with what the
    // drive now holds. Tracks are reached through the cache only, so nothing is
    // re-read from the drive, and only the tracks that actually carried an
    // override are touched.
    int clearedTracks = 0;
    const QStringList overriddenLocations = FsMetaOverrideStore::overriddenLocations();
    for (const QString& location : overriddenLocations) {
        const TrackPointer pTrack = GlobalTrackCacheLocker().lookupTrackByRef(
                TrackRef::fromFilePath(location));
        if (!pTrack) {
            // Not loaded anymore; its override is gone from the drive and the
            // next load starts from the source library.
            continue;
        }
        if (FsMetaOverrideStore::restoreImportedRating(pTrack.get())) {
            ++clearedTracks;
        }
    }

    // The Rekordbox views read their stars from the copy of the device's own
    // library this unit scanned, not from the tracks, so they need telling.
    emit metaOverridesCleared();

    if (Notifications* pNotifications = Notifications::tryInstance()) {
        if (driveErrors) {
            pNotifications->publish(
                    tr("Ratings cleared, but some USB drives could not be "
                       "written to"),
                    Notifications::Severity::Warning);
        } else if (clearedDrives > 0) {
            pNotifications->publish(
                    tr("Ratings cleared on %n USB drive(s)",
                            nullptr,
                            clearedDrives),
                    Notifications::Severity::Info);
        } else {
            pNotifications->publish(tr("No USB drives to clear ratings from"),
                    Notifications::Severity::Info);
        }
    }
    kLogger.info() << "Cleared Bite DJ metadata overrides on" << clearedDrives
                   << "USB drive(s) and on" << clearedTracks << "loaded track(s)";
}

void Library::slotResetPlayedTracks(double value) {
    if (value <= 0) {
        return;
    }
    // Session state only: the models repaint themselves off
    // PlayedTracks::playedTracksChanged. All-time play counts in the database
    // are deliberately left alone — this clears the "already spent tonight"
    // tint, not the track's history.
    PlayedTracks::instance().clear();
    if (Notifications* pNotifications = Notifications::tryInstance()) {
        pNotifications->publish(tr("Played track markers reset"),
                Notifications::Severity::Info);
    }
    kLogger.info() << "Reset played track markers for this session";
}

void Library::slotKeyMatchChanged(double value) {
    int mode = static_cast<int>(value);
    if (mode < 0 || mode >= HarmonicMatch::kModeCount) {
        mode = static_cast<int>(HarmonicMatch::kModeDefault);
    }
    HarmonicMatch::instance().setMode(static_cast<HarmonicMatch::Mode>(mode));
    m_pConfig->setValue(mixxx::library::prefs::kKeyMatchConfigKey, mode);
}

void Library::slotRekordboxKeyChanged(double value) {
    const bool enabled = value != 0.0;
    RekordboxKeyDisplay::instance().setEnabled(enabled);
    m_pConfig->setValue(mixxx::library::prefs::kRekordboxKeyConfigKey, enabled);
}

LibraryTableModel* Library::trackTableModel() const {
    VERIFY_OR_DEBUG_ASSERT(m_pMixxxLibraryFeature) {
        return nullptr;
    }

    return m_pMixxxLibraryFeature->trackTableModel();
}

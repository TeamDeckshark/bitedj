#include "library/waveformpreviewcache.h"

#include <QMetaObject>

#include "library/dao/fsanalysiscache.h"
#include "library/rekordbox/rekordboxanalysis.h"
#include "library/waveformpreview.h"
#include "moc_waveformpreviewcache.cpp"
#include "util/rtscheduling.h"
#include "waveform/waveform.h"
#include "waveform/waveformfactory.h"

namespace {

// Previews kept: a few screens of rows either way. One is at most 1200
// columns of 10 bytes.
constexpr int kMaxEntries = 300;
// Rows waiting to be read. Older requests are dropped: they have scrolled away.
constexpr int kMaxPending = 32;
// A track without a preview is looked at again after this long, in case it has
// been analysed since.
constexpr qint64 kRetryNoPreviewMs = 30000;

WaveformPreviewCache* s_pInstance = nullptr;

} // namespace

/// Reads previews on WaveformPreviewCache's worker thread. Owns the
/// FsAnalysisCache it reads Bite DJ's summaries with, which is bound to the
/// thread that uses it.
class WaveformPreviewLoader : public QObject {
  public:
    explicit WaveformPreviewLoader(UserSettingsPointer pConfig)
            : m_pConfig(std::move(pConfig)) {
    }

    std::shared_ptr<const WaveformPreview> load(
            const QString& location, const QString& anlzPath) {
        if (!anlzPath.isEmpty()) {
            if (auto pPreview = WaveformPreview::fromRekordbox(anlzPath)) {
                return pPreview;
            }
        }
        if (!m_pFsAnalysisCache) {
            m_pFsAnalysisCache = std::make_unique<FsAnalysisCache>(m_pConfig);
        }
        if (!m_pFsAnalysisCache->isEnabled()) {
            return nullptr;
        }
        const auto analysis = m_pFsAnalysisCache->getWaveSummaryForTrack(location);
        if (!analysis ||
                WaveformFactory::waveformSummaryVersionToVersionClass(
                        analysis->version) != WaveformFactory::VC_USE) {
            return nullptr;
        }
        const std::unique_ptr<Waveform> pSummary(
                WaveformFactory::loadWaveformFromAnalysis(*analysis));
        return pSummary ? WaveformPreview::fromSummary(*pSummary) : nullptr;
    }

    /// Closes the analysis cache's connections, on the worker thread.
    void release() {
        m_pFsAnalysisCache.reset();
    }

  private:
    const UserSettingsPointer m_pConfig;
    std::unique_ptr<FsAnalysisCache> m_pFsAnalysisCache;
};

WaveformPreviewCache::WaveformPreviewCache(UserSettingsPointer pConfig, QObject* pParent)
        : QObject(pParent),
          m_pLoader(new WaveformPreviewLoader(std::move(pConfig))),
          m_entries(kMaxEntries) {
    m_thread.setObjectName(QStringLiteral("WaveformPreview"));
    m_pLoader->moveToThread(&m_thread);
    // Previews are never urgent, and their reads must not queue in front of a
    // deck reading the playing track from the same USB stick. On Linux
    // QThread::LowPriority alone does nothing: SCHED_OTHER has one priority
    // level. So the thread demotes itself to background CPU and I/O priority
    // once it runs, as FsAnalysisWriter and the analyzers do.
    QObject::connect(
            &m_thread,
            &QThread::started,
            m_pLoader,
            []() {
                mixxx::demoteCurrentThreadToBackground("WaveformPreview");
            },
            Qt::DirectConnection);
    // LowPriority still matters: without it the thread would inherit the
    // GUI thread's SCHED_FIFO policy.
    m_thread.start(QThread::LowPriority);
    s_pInstance = this;
}

WaveformPreviewCache::~WaveformPreviewCache() {
    s_pInstance = nullptr;
    // Runs after any read in progress, so the loader is idle afterwards.
    WaveformPreviewLoader* pLoader = m_pLoader;
    QMetaObject::invokeMethod(
            m_pLoader,
            [pLoader]() {
                pLoader->release();
            },
            Qt::BlockingQueuedConnection);
    m_thread.quit();
    m_thread.wait();
    delete m_pLoader;
}

// static
WaveformPreviewCache* WaveformPreviewCache::tryInstance() {
    return s_pInstance;
}

std::shared_ptr<const WaveformPreview> WaveformPreviewCache::get(const QString& location) {
    if (location.isEmpty()) {
        return nullptr;
    }
    if (Entry* pEntry = m_entries.object(location)) {
        if (pEntry->pPreview || !pEntry->age.hasExpired(kRetryNoPreviewMs)) {
            return pEntry->pPreview;
        }
        m_entries.remove(location);
    }
    if (location != m_loading) {
        m_pending.removeOne(location);
        m_pending.prepend(location);
        while (m_pending.size() > kMaxPending) {
            m_pending.removeLast();
        }
        loadNext();
    }
    return nullptr;
}

void WaveformPreviewCache::loadNext() {
    if (!m_loading.isEmpty() || m_pending.isEmpty()) {
        return;
    }
    m_loading = m_pending.takeFirst();
    // The rekordbox lookup reads the library database, on this thread.
    QString anlzPath;
    if (const auto entry = RekordboxAnalysis::lookup(m_loading)) {
        anlzPath = entry->anlzPath;
    }
    WaveformPreviewLoader* pLoader = m_pLoader;
    QMetaObject::invokeMethod(
            m_pLoader,
            [this, pLoader, location = m_loading, anlzPath]() {
                auto pPreview = pLoader->load(location, anlzPath);
                QMetaObject::invokeMethod(
                        this,
                        [this, location, pPreview]() {
                            loaded(location, pPreview);
                        },
                        Qt::QueuedConnection);
            },
            Qt::QueuedConnection);
}

void WaveformPreviewCache::loaded(
        const QString& location, std::shared_ptr<const WaveformPreview> pPreview) {
    m_loading.clear();
    auto* pEntry = new Entry{std::move(pPreview), QElapsedTimer()};
    pEntry->age.start();
    const bool hasPreview = pEntry->pPreview != nullptr;
    m_entries.insert(location, pEntry);
    if (hasPreview) {
        emit previewLoaded(location);
    }
    loadNext();
}

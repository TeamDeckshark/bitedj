#include "library/dao/fsanalysiswriter.h"

#include <QElapsedTimer>
#include <QFileInfo>
#include <QMutexLocker>
#include <QObject>
#include <QThread>
#include <QtDebug>

#include "library/dao/fsanalysiscache.h"
#include "library/rekordbox/rekordboxanalysis.h"
#include "library/rekordbox/rekordboxconstants.h"
#include "util/rtscheduling.h"

namespace {

const char kLogTag[] = "FsAnalysisWriter";

/// How long a flush waits for the drive. A healthy stick takes a few seconds
/// for one track's saves at worst; a drive that has stopped answering takes
/// forever, and the eject (and with it the GUI) must not wait for that.
constexpr int kFlushTimeoutMillis = 10000;

} // anonymous namespace

// static
QMutex FsAnalysisWriter::s_registryMutex;
// static
QSet<FsAnalysisWriter*> FsAnalysisWriter::s_instances;

void FsAnalysisWriter::Save::merge(const Save& newer) {
    if (newer.hasAnalyses) {
        hasAnalyses = true;
        waveform = newer.waveform;
        waveformSummary = newer.waveformSummary;
    }
    if (newer.hasBeats) {
        hasBeats = true;
        beats = newer.beats;
    }
    if (newer.hasKeys) {
        hasKeys = true;
        keys = newer.keys;
    }
}

FsAnalysisWriter::FsAnalysisWriter(UserSettingsPointer pConfig)
        : m_pConfig(pConfig),
          m_pThread(new QThread()),
          m_pWorkerContext(new QObject()),
          m_tasksInFlight(0) {
    m_pThread->setObjectName(QStringLiteral("FsAnalysisWriter"));
    m_pWorkerContext->moveToThread(m_pThread);
    // Direct, so this runs on the new thread before its event loop starts, i.e.
    // before any save() posted in the meantime: none of them can find the cache
    // missing.
    QObject::connect(
            m_pThread,
            &QThread::started,
            m_pWorkerContext,
            [this]() {
                // Same demotion as FsHistoryWorker and the analyzers, and for
                // the same reasons: nothing waits on these writes, they spend
                // their time blocked on a USB stick, and their I/O must not
                // queue in front of a deck reading the track that is playing.
                // Stated from inside the thread because it is created by the
                // SCHED_FIFO GUI thread.
                mixxx::demoteCurrentThreadToBackground(kLogTag);
                // Created here so its connections belong to this thread.
                m_pCache = std::make_unique<FsAnalysisCache>(m_pConfig);
            },
            Qt::DirectConnection);
    // finished is emitted on the thread itself, so with a direct connection the
    // cache, and its connections, are torn down where they were opened.
    QObject::connect(
            m_pThread,
            &QThread::finished,
            m_pWorkerContext,
            [this]() {
                m_pCache.reset();
            },
            Qt::DirectConnection);
    QObject::connect(m_pThread,
            &QThread::finished,
            m_pWorkerContext,
            &QObject::deleteLater);
    m_pThread->start(QThread::LowPriority);

    QMutexLocker locker(&s_registryMutex);
    s_instances.insert(this);
}

FsAnalysisWriter::~FsAnalysisWriter() {
    {
        QMutexLocker locker(&s_registryMutex);
        s_instances.remove(this);
    }
    // Shutting down is not a reason to drop the analysis of the last tracks
    // played, so the queue is drained first (bounded, like an eject). Anything
    // still posted when the event loop quits is dropped unrun, which touches
    // nothing; the unbounded wait() is what guarantees no write is still
    // running inside this object when it goes.
    flush(QString());
    m_pThread->quit();
    m_pThread->wait();
    delete m_pThread;
}

void FsAnalysisWriter::save(const QString& trackLocation, const Save& requested) {
    Save save = requested;
    // FsAnalysisCache never stores rekordbox's grid or key: they are read from
    // the drive's export on every load, and the slots keep Bite DJ's own. Drop
    // them here rather than leave that to the write, or pendingBeats() and
    // pendingKeys() would hand them back as if they were Bite DJ's.
    if (save.hasBeats && RekordboxAnalysis::isRekordboxBeats(save.beats)) {
        save.hasBeats = false;
        save.beats.reset();
    }
    if (save.hasKeys &&
            save.keys.getSubVersion() == mixxx::rekordboxconstants::keysSubversion) {
        save.hasKeys = false;
        save.keys = Keys();
    }
    if (trackLocation.isEmpty() ||
            !(save.hasAnalyses || save.hasBeats || save.hasKeys)) {
        return;
    }
    {
        QMutexLocker locker(&m_mutex);
        Pending& pending = m_pending[trackLocation];
        pending.save.merge(save);
        ++pending.generation;
        if (pending.queued) {
            // The task already posted for this track will write the merged
            // entry; a drive that is behind gets one write, not a backlog.
            return;
        }
        pending.queued = true;
        ++m_tasksInFlight;
    }
    QMetaObject::invokeMethod(
            m_pWorkerContext,
            [this, trackLocation]() {
                writePending(trackLocation);
                {
                    QMutexLocker locker(&m_mutex);
                    --m_tasksInFlight;
                }
                m_drained.wakeAll();
            },
            Qt::QueuedConnection);
}

void FsAnalysisWriter::writePending(const QString& trackLocation) {
    Save save;
    quint64 generation = 0;
    {
        QMutexLocker locker(&m_mutex);
        const auto it = m_pending.find(trackLocation);
        if (it == m_pending.end()) {
            return;
        }
        save = it->save;
        generation = it->generation;
        // A save() from here on posts a task of its own, which runs after this
        // one and writes the merged entry again.
        it->queued = false;
    }

    // A drive that went away while this waited (ejected, or pulled) is not
    // written to: FsAnalysisCache resolves the database through the mount
    // table, and a path whose mount is gone resolves to whatever is mounted
    // above it.
    if (m_pCache && m_pCache->isEnabled() && QFileInfo::exists(trackLocation)) {
        if (save.hasAnalyses) {
            m_pCache->saveTrackAnalyses(
                    trackLocation, save.waveform, save.waveformSummary);
        }
        if (save.hasBeats) {
            m_pCache->saveTrackBeats(trackLocation, save.beats);
        }
        if (save.hasKeys) {
            m_pCache->saveTrackKeys(trackLocation, save.keys);
        }
    }

    QMutexLocker locker(&m_mutex);
    const auto it = m_pending.find(trackLocation);
    if (it != m_pending.end() && it->generation == generation) {
        // Nothing newer arrived while writing: what the drive holds now is
        // the latest, so loads can read it from there again.
        m_pending.erase(it);
    }
}

std::optional<mixxx::BeatsPointer> FsAnalysisWriter::pendingBeats(
        const QString& trackLocation) const {
    QMutexLocker locker(&m_mutex);
    const auto it = m_pending.constFind(trackLocation);
    if (it == m_pending.constEnd() || !it->save.hasBeats) {
        return std::nullopt;
    }
    return it->save.beats;
}

std::optional<Keys> FsAnalysisWriter::pendingKeys(const QString& trackLocation) const {
    QMutexLocker locker(&m_mutex);
    const auto it = m_pending.constFind(trackLocation);
    if (it == m_pending.constEnd() || !it->save.hasKeys) {
        return std::nullopt;
    }
    return it->save.keys;
}

void FsAnalysisWriter::flush(const QString& mountPoint) {
    QMutexLocker locker(&m_mutex);
    if (m_tasksInFlight == 0) {
        return;
    }
    QElapsedTimer elapsed;
    elapsed.start();
    while (m_tasksInFlight > 0) {
        const qint64 remaining = kFlushTimeoutMillis - elapsed.elapsed();
        if (remaining <= 0 ||
                !m_drained.wait(&m_mutex, static_cast<unsigned long>(remaining))) {
            qWarning() << kLogTag << ": analysis is still being written"
                       << (mountPoint.isEmpty() ? QStringLiteral("(shutdown)")
                                                : QStringLiteral("to ") + mountPoint)
                       << "after" << kFlushTimeoutMillis << "ms; carrying on without it";
            return;
        }
    }
}

// static
void FsAnalysisWriter::flushFilesystem(const QString& mountPoint) {
    // Held across the flush so a writer cannot be destroyed under us; its
    // destructor takes the same mutex before tearing the thread down, and the
    // writer thread never takes it, so this cannot deadlock.
    QMutexLocker locker(&s_registryMutex);
    for (FsAnalysisWriter* pWriter : std::as_const(s_instances)) {
        pWriter->flush(mountPoint);
    }
}

// static
std::optional<mixxx::BeatsPointer> FsAnalysisWriter::anyPendingBeats(
        const QString& trackLocation) {
    QMutexLocker locker(&s_registryMutex);
    for (const FsAnalysisWriter* pWriter : std::as_const(s_instances)) {
        if (auto pending = pWriter->pendingBeats(trackLocation)) {
            return pending;
        }
    }
    return std::nullopt;
}

// static
std::optional<Keys> FsAnalysisWriter::anyPendingKeys(const QString& trackLocation) {
    QMutexLocker locker(&s_registryMutex);
    for (const FsAnalysisWriter* pWriter : std::as_const(s_instances)) {
        if (auto pending = pWriter->pendingKeys(trackLocation)) {
            return pending;
        }
    }
    return std::nullopt;
}

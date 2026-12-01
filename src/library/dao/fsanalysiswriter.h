#pragma once

#include <QHash>
#include <QMutex>
#include <QSet>
#include <QString>
#include <QWaitCondition>
#include <memory>
#include <optional>

#include "preferences/usersettings.h"
#include "track/beats.h"
#include "track/keys.h"
#include "waveform/waveform.h"

class FsAnalysisCache;
class QObject;
class QThread;

/// TrackDAO's writes to a drive's analysis cache, on a thread of their own.
///
/// Saving a track used to write its waveforms, beat grid and key straight into
/// `<drive>/.bitedj/analysis.sqlite` from the GUI thread: three commits, each
/// a journal created, fsynced and deleted on a FAT stick. That is seconds on a
/// healthy drive, and on a slow one it is as long as the drive takes. A field
/// capture (20261125.1) had the GUI thread blocked 11 s in fdatasync on the
/// journal, 15 s in SQLite's busy handler waiting for an analyzer that held the
/// same file's write lock, and 44 s in a pwrite to a stick that had stopped
/// answering — the screen and the jog wheels frozen throughout. None of it is
/// work the event loop needs to wait for: the track object already holds the
/// analysis, and the drive only has to have it by the next load.
///
/// So save() records what is to be written and returns, and the writes happen
/// here in arrival order. Saves of the same track that pile up while the drive
/// is busy collapse into one (each part — waveforms, beats, keys — keeps its
/// latest value), which is also what a slow drive needs most.
///
/// Until a save has landed, the drive still holds the old analysis, so a load
/// in that window must not take it from there: pendingBeats()/pendingKeys()
/// answer with what is on its way, and TrackDAO consults them first.
///
/// Only the eject (and Library → Clear) need the drive itself to be quiet; they
/// call flushFilesystem(), which waits a bounded time. Shutdown drains the
/// queue the same way.
class FsAnalysisWriter {
  public:
    /// What to write for one track. Each part is written only if its `has`
    /// flag is set; a null `beats` or keys without a version clear the stored
    /// entry, as with FsAnalysisCache's own save calls.
    struct Save {
        bool hasAnalyses = false;
        ConstWaveformPointer waveform;
        ConstWaveformPointer waveformSummary;
        bool hasBeats = false;
        mixxx::BeatsPointer beats;
        bool hasKeys = false;
        Keys keys;

        /// Lay `newer` over this one: each part `newer` carries replaces ours.
        void merge(const Save& newer);
    };

    explicit FsAnalysisWriter(UserSettingsPointer pConfig);
    ~FsAnalysisWriter();

    FsAnalysisWriter(const FsAnalysisWriter&) = delete;
    FsAnalysisWriter& operator=(const FsAnalysisWriter&) = delete;

    /// Queue `save` for the track at `trackLocation` and return at once. A
    /// rekordbox grid or key in it is ignored, as FsAnalysisCache would.
    void save(const QString& trackLocation, const Save& save);

    /// The beat grid on its way to the drive for `trackLocation`, if a save
    /// carrying one has not landed yet. The inner pointer may be null: a
    /// pending clear.
    std::optional<mixxx::BeatsPointer> pendingBeats(const QString& trackLocation) const;

    /// The keys on their way to the drive for `trackLocation`, if any.
    std::optional<Keys> pendingKeys(const QString& trackLocation) const;

    /// pendingBeats()/pendingKeys() asked of every live writer, for readers of
    /// the drive's cache that have no writer of their own (RekordboxAnalysis).
    static std::optional<mixxx::BeatsPointer> anyPendingBeats(const QString& trackLocation);
    static std::optional<Keys> anyPendingKeys(const QString& trackLocation);

    /// Block until every save queued so far (on every writer) has been carried
    /// out, or a few seconds have passed. There is one queue per writer for all
    /// drives, so this waits out the other drives' saves too; `mountPoint` only
    /// says what is being waited for in the log. Bounded, so a stick that has
    /// stopped answering delays an eject rather than freezing the unit. Safe to
    /// call from any thread but a writer's own.
    static void flushFilesystem(const QString& mountPoint);

  private:
    struct Pending {
        Save save;
        /// Bumped by every save(); lets the worker tell whether the entry it
        /// wrote is still the latest, i.e. whether it may forget it.
        quint64 generation = 0;
        /// A task that will pick this entry up is already posted.
        bool queued = false;
    };

    /// Worker thread: write whatever is pending for `trackLocation`.
    void writePending(const QString& trackLocation);
    void flush(const QString& mountPoint);

    const UserSettingsPointer m_pConfig;
    QThread* m_pThread;
    /// Lives on m_pThread; the object queued tasks are posted to.
    QObject* m_pWorkerContext;
    /// Created and used on m_pThread only, so its SQLite connections belong to
    /// it, and destroyed there when the thread finishes.
    std::unique_ptr<FsAnalysisCache> m_pCache;

    mutable QMutex m_mutex;
    QWaitCondition m_drained;
    QHash<QString, Pending> m_pending;
    /// Tasks posted and not yet finished; what flush() waits on.
    int m_tasksInFlight;

    /// Every live writer, so the eject path can reach one without being handed
    /// a pointer through the library. Mirrors FsHistoryWorker's registry.
    static QMutex s_registryMutex;
    static QSet<FsAnalysisWriter*> s_instances;
};

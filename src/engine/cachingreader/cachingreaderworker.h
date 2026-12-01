#pragma once

#include <QElapsedTimer>
#include <QMutex>
#include <QString>

#include "audio/frame.h"
#include "audio/types.h"
#include "engine/cachingreader/cachingreaderchunk.h"
#include "engine/engineworker.h"
#include "sources/audiosource.h"
#include "track/track_decl.h"

template<class DataType>
class FIFO;

// POD with trivial ctor/dtor/copy for passing through FIFO
typedef struct CachingReaderChunkReadRequest {
    CachingReaderChunk* chunk;
    // Bite DJ: requested while the deck was fast-searching (SHIFT+jog), where
    // the playhead outruns the decoder and most of what is read is never
    // heard. The worker decodes these off the RT ladder, see run().
    bool speculative;

    void giveToWorker(CachingReaderChunkForOwner* chunkForOwner) {
        DEBUG_ASSERT(chunkForOwner);
        chunk = chunkForOwner;
        speculative = false;
        chunkForOwner->giveToWorker();
    }
} CachingReaderChunkReadRequest;

enum ReaderStatus {
    TRACK_LOADED,
    TRACK_UNLOADED,
    CHUNK_READ_SUCCESS,
    CHUNK_READ_EOF,
    CHUNK_READ_INVALID,
    CHUNK_READ_DISCARDED, // response without frame index range!
};

// POD with trivial ctor/dtor/copy for passing through FIFO
typedef struct ReaderStatusUpdate {
  private:
    CachingReaderChunk* chunk;
    SINT readableFrameIndexRangeStart;
    SINT readableFrameIndexRangeEnd;

  public:
    ReaderStatus status;

    void init(
            ReaderStatus statusArg,
            CachingReaderChunk* chunkArg,
            const mixxx::IndexRange& readableFrameIndexRangeArg) {
        status = statusArg;
        chunk = chunkArg;
        readableFrameIndexRangeStart = readableFrameIndexRangeArg.start();
        readableFrameIndexRangeEnd = readableFrameIndexRangeArg.end();
    }

    static ReaderStatusUpdate readDiscarded(
            CachingReaderChunk* chunk) {
        ReaderStatusUpdate update;
        update.init(CHUNK_READ_DISCARDED, chunk, mixxx::IndexRange());
        return update;
    }

    static ReaderStatusUpdate trackLoaded(
            const mixxx::IndexRange& readableFrameIndexRange) {
        DEBUG_ASSERT(!readableFrameIndexRange.empty());
        ReaderStatusUpdate update;
        update.init(TRACK_LOADED, nullptr, readableFrameIndexRange);
        return update;
    }

    static ReaderStatusUpdate trackUnloaded() {
        ReaderStatusUpdate update;
        update.init(TRACK_UNLOADED, nullptr, mixxx::IndexRange());
        return update;
    }

    CachingReaderChunkForOwner* takeFromWorker() {
        CachingReaderChunkForOwner* pChunk = nullptr;
        if (chunk) {
            DEBUG_ASSERT(dynamic_cast<CachingReaderChunkForOwner*>(chunk));
            pChunk = static_cast<CachingReaderChunkForOwner*>(chunk);
            chunk = nullptr;
            pChunk->takeFromWorker();
        }
        return pChunk;
    }

    mixxx::IndexRange readableFrameIndexRange() const {
        return mixxx::IndexRange::between(
                readableFrameIndexRangeStart,
                readableFrameIndexRangeEnd);
    }
} ReaderStatusUpdate;

class CachingReaderWorker : public EngineWorker {
    Q_OBJECT

  public:
    // Construct a CachingReader with the given group.
    CachingReaderWorker(const QString& group,
            FIFO<CachingReaderChunkReadRequest>* pChunkReadRequestFIFO,
            FIFO<ReaderStatusUpdate>* pReaderStatusFIFO);
    ~CachingReaderWorker() override = default;

    // Request to load a new track. wake() must be called afterwards.
    void newTrack(TrackPointer pTrack);

    // Run upkeep operations like loading tracks and reading from file. Run by a
    // thread pool via the EngineWorkerScheduler.
    void run() override;

    void quitWait();

  signals:
    // Emitted once a new track is loaded and ready to be read from.
    void trackLoading();
    void trackLoaded(TrackPointer pTrack, mixxx::audio::SampleRate sampleRate, double numSamples);
    void trackLoadFailed(TrackPointer pTrack, const QString& reason);

  private:
    const QString m_group;
    QString m_tag;

    // Thread-safe FIFOs for communication between the engine callback and
    // reader thread.
    FIFO<CachingReaderChunkReadRequest>* m_pChunkReadRequestFIFO;
    FIFO<ReaderStatusUpdate>* m_pReaderStatusFIFO;

    // Queue of Tracks to load, and the corresponding lock. Must acquire the
    // lock to touch.
    QMutex m_newTrackMutex;
    QAtomicInt m_newTrackAvailable;
    TrackPointer m_pNewTrack;

    void discardAllPendingRequests();

    /// call to be prepare for new tracks
    /// Make sure engine has been stopped before
    void closeAudioSource();

    /// Internal method to unload a track.
    /// does not emit signals
    void unloadTrack();

    /// Internal method to load a track. Emits trackLoaded when finished.
    void loadTrack(const TrackPointer& pTrack);

    /// Bite DJ: re-open the file backing the currently loaded track after a
    /// read came back short, keeping the deck's position.
    ///
    /// A read that returns less than the source says is readable -- nothing at
    /// all, or a partial chunk -- means the file handle died under us, not that
    /// the track ended (see the long note in
    /// AudioSource::readSampleFrames). On this device that is
    /// routine: the Pi hangs every USB port off one hub, so a controller
    /// power-cycling can re-enumerate the music drive along with the audio
    /// interface, and every decoder FD pointing into it goes stale. Nothing
    /// used to retry, so the deck played silence with a moving playhead until
    /// the track was reloaded by hand.
    ///
    /// Returns true when the file re-opened onto identical content, in which
    /// case playback simply carries on. The previous source is left in place
    /// on failure so the caller never sees a null m_pAudioSource.
    bool reopenAudioSource();

    /// Bite DJ: give up on the current track and let the deck eject it.
    /// Emits trackLoadFailed, which EngineBuffer turns into ejectTrack() and
    /// BaseTrackPlayer surfaces to the user. The reader state machine is then
    /// driven through its normal unload path by the resulting newTrack(null).
    void declareTrackUnreadable();

    ReaderStatusUpdate processReadRequest(
            const CachingReaderChunkReadRequest& request);

    void verifyFirstSound(const CachingReaderChunk* pChunk);

    // The current audio source of the track loaded
    mixxx::AudioSourcePointer m_pAudioSource;

    // Bite DJ: the track m_pAudioSource was opened from, kept so a dead file
    // handle can be re-opened without going through a full track load (which
    // would reset the deck to its cue point). Reset together with
    // m_pAudioSource in closeAudioSource().
    TrackPointer m_pTrack;
    // Bite DJ: the file registered with mixxx::TrackPageCache while it is
    // loaded; empty when none is.
    QString m_pageCachePath;

    // Bite DJ: read-failure recovery state, all touched only by the reader
    // thread. m_readFailureTimer runs from the first short read of a burst
    // (empty or partial) and bounds how long a deck is allowed to sit silent
    // while we retry -- it is cleared only by a read that comes back complete;
    // m_lastReopenAttempt rate-limits the re-open so a drive that is really
    // gone is not re-opened once per chunk request; m_gaveUpOnTrack stops the
    // retries once declareTrackUnreadable() has asked for the eject, which
    // takes a few more requests to actually arrive.
    QElapsedTimer m_readFailureTimer;
    QElapsedTimer m_lastReopenAttempt;
    bool m_gaveUpOnTrack;

    mixxx::audio::FramePos m_firstSoundFrameToVerify;

    // Temporary buffer for reading samples from all channels
    // before conversion to a stereo signal.
    mixxx::SampleBuffer m_tempReadBuffer;

    QAtomicInt m_stop;

    // Whether run() got its SCHED_FIFO rung, i.e. whether there is a realtime
    // priority to step down from for speculative reads (and back up to).
    bool m_realtime;
};

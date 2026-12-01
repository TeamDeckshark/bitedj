#pragma once

#include <QElapsedTimer>
#include <QString>
#include <QTimer>
#include <memory>
#include <vector>

#include "library/rekordbox/rekordboxanlz.h"
#include "track/track_decl.h"
#include "waveform/waveform.h"

/// Bite DJ: shows rekordbox's own waveform for a track that plays with
/// rekordbox's analysis, instead of computing one.
///
/// Rekordbox stores the waveform it drew in the track's ANLZ `.EXT`, which a
/// load reads anyway for the cues. Bite DJ's waveform needs the whole audio
/// file decoded, which on a slow stick took a minute (20261130.1: 62 s and
/// 48 s for two AIFFs). So a track whose AnalysisSource is Rekordbox gets
/// rekordbox's waveform, and the analyzer, finding one on the track, never
/// decodes the file for it. Bite DJ's waveform is only computed for a track
/// the DJ switched to Bite DJ's analysis, or one rekordbox never analysed.
///
/// The waveform is not shown all at once. It is revealed front to back as
/// TrackPageCache reads the audio file into memory, so the part that is drawn
/// is the part that plays without waiting on the drive, and the flat rest is
/// what is still to come. The overview fills in the same way.
///
/// A rekordbox waveform is never written to the drive's analysis cache, which
/// only writes waveforms the analyzer marked SaveState::SavePending; this one
/// stays NotSaved. It is recognised by its version (isRekordbox()).
///
/// GUI thread only.
class RekordboxWaveform {
  public:
    /// Put rekordbox's waveform and overview, read from the `.EXT` next to
    /// `anlzPath` (the track's `.DAT`), on `pTrack`, and start revealing them.
    /// Returns false, leaving the track as it was, when the export holds no
    /// scrolling waveform, the file cannot be read, or the track's duration
    /// is not known yet.
    static bool attach(const TrackPointer& pTrack, const QString& anlzPath);

    /// Take rekordbox's waveforms off `pTrack`, for the analyzer to put Bite
    /// DJ's there. Returns whether there were any.
    static bool detach(const TrackPointer& pTrack);

    static bool isRekordbox(const ConstWaveformPointer& pWaveform);

  private:
    struct Reveal {
        TrackWeakPointer pTrack;
        QString location;
        std::shared_ptr<const std::vector<mixxx::rekordbox::WaveformColumn>> pColumns;
        double audioSampleRate = 0;
        // The track duration the waveforms are sized for, in seconds.
        double duration = 0;
        // Seconds to add to a track time to get rekordbox's time for it.
        double rekordboxOffset = 0;
        WaveformPointer pWaveform;
        WaveformPointer pSummary;
        // Visual samples filled so far, per waveform.
        int waveformDone = 0;
        int summaryDone = 0;
        QElapsedTimer age;
        bool seenReadAhead = false;
    };

    RekordboxWaveform();
    static RekordboxWaveform& instance();

    /// (Re)creates `pReveal`'s waveforms, empty, for a track `duration`
    /// seconds long. Returns false if that is too short to draw.
    static bool makeWaveforms(Reveal* pReveal, double duration);
    void start(Reveal reveal);
    void tick();
    /// Fills `pReveal` up to `fraction` of the track. Returns true once it is
    /// whole.
    static bool revealTo(Reveal* pReveal, const TrackPointer& pTrack, double fraction);

    std::vector<Reveal> m_reveals;
    QTimer m_timer;
};

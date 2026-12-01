#pragma once

#include <QString>
#include <QStringList>
#include <vector>

#include "audio/types.h"
#include "track/beats.h"
#include "track/track_decl.h"

namespace mixxx {
namespace rekordbox {

/// Import beats and/or cues from a rekordbox ANLZ file onto a track.
///
/// `ignoreCues` picks which half of the file is read: beats when true, cues
/// when false. Both halves are never wanted from the same file — the beat grid
/// is only correct in the legacy `.DAT`, while cues are preferred from the
/// `.EXT` when one exists.
///
/// The cue pass treats the ANLZ file as the authority for the whole track:
/// hot cues land in the hot cue bank, memory cues in the memory cue bank (see
/// `kHotCueBankStart` / `kMemoryCueBankStart` in `track/cueinfo.h`), and any
/// hotcue slot the file does not describe is cleared. Cues that survive are
/// updated in place, because this runs on every load of a track that a deck
/// may already be playing.
///
/// Throws if the file cannot be parsed. The whole file is parsed before the
/// track is touched, so a truncated or corrupt file leaves the track as it was.
///
/// Declared here rather than kept file-local so that it can be tested
/// directly; the definition lives in rekordboxfeature.cpp.
void readAnalyze(TrackPointer track,
        audio::SampleRate sampleRate,
        int timingOffset,
        bool ignoreCues,
        const QString& anlzPath);

/// Run both `readAnalyze` passes for a track's `.DAT` path: beats from the
/// `.DAT`, then cues from the `.EXT`, or from the `.DAT` again when the export
/// has no `.EXT`. Each pass fails on its own, so a corrupt `.EXT` still leaves
/// the grid and a corrupt `.DAT` still leaves the cues. With `importBeats`
/// false only the cue pass runs.
///
/// Returns the paths that exist but could not be read. A track rekordbox never
/// analysed has no ANLZ file at all, which is not a failure.
QStringList readAnalyzeFiles(TrackPointer track,
        audio::SampleRate sampleRate,
        int timingOffset,
        const QString& anlzPath,
        bool importBeats = true);

/// The beat grid of the ANLZ file at `anlzPath` (the legacy `.DAT`, which is
/// the only one whose grid is right), without touching any track. The grid is
/// tagged with `rekordboxconstants::beatsSubversion`.
///
/// Returns null when there is no such file or it holds no grid (a track
/// rekordbox never analysed). Throws if the file cannot be parsed.
BeatsPointer readBeatGrid(const QString& anlzPath,
        audio::SampleRate sampleRate,
        int timingOffset);

/// One column of rekordbox's scrolling waveform, in the bands Bite DJ's own
/// waveform uses, each 0-255. Rekordbox stores 150 columns a second.
struct WaveformColumn {
    unsigned char low = 0;
    unsigned char mid = 0;
    unsigned char high = 0;
    unsigned char all = 0;
};
constexpr double kWaveformColumnsPerSecond = 150.0;

/// Rekordbox's scrolling waveform for the track whose ANLZ `.DAT` is at
/// `anlzPath`, read from the `.EXT` next to it, which a load reads anyway for
/// the cues: the colour waveform (PWV5) if there is one, else the blue one
/// (PWV3). Empty when the export has neither (no `.EXT`, or an old rekordbox).
/// Throws if the file cannot be parsed.
///
/// PWV5 is a big-endian 16-bit word per column: red, green and blue in 3 bits
/// each, then a 5-bit height. The height becomes `all`, and the colour is
/// spread over low (red), mid (green) and high (blue) with its brightest
/// channel at the full height, which the RGB renderers turn back into roughly
/// rekordbox's colour. PWV3 is a byte per column, a 5-bit height under a 3-bit
/// whiteness, and has no bands, so all four get the height.
std::vector<WaveformColumn> readScrollWaveform(const QString& anlzPath);

/// Milliseconds to take off every rekordbox timestamp (cues, loops, beats) for
/// the audio file at `location`, because rekordbox's MP3 decoder and ours do
/// not agree on where some files start. Zero for anything but those MP3s.
/// Remembered per location, as finding out reads through the file.
int timingOffsetForFile(const QString& location);

} // namespace rekordbox
} // namespace mixxx

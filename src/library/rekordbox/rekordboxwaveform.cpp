#include "library/rekordbox/rekordboxwaveform.h"

#include <QtDebug>
#include <algorithm>
#include <cmath>
#include <exception>

#include "track/track.h"
#include "util/trackpagecache.h"

namespace {

using mixxx::rekordbox::WaveformColumn;

// The version a rekordbox waveform carries. WaveformFactory never produces it,
// so a waveform with it is always one of ours.
const QString kVersion = QStringLiteral("Rekordbox-ANLZ");

// The same resolutions AnalyzerWaveform uses, so every renderer and the
// overview see what they are used to.
constexpr int kWaveformVisualSampleRate = 441;
constexpr int kSummaryVisualSamples = 2 * 1920;

constexpr int kTickMs = 100;

// A deck reader holds the file within a few hundred ms of the load. If none
// ever does (a load that failed, a build without the page cache), nothing is
// reading the file in, and the waveform is shown whole.
constexpr qint64 kNoReadAheadMs = 5000;

unsigned char lerp(unsigned char a, unsigned char b, double f) {
    return static_cast<unsigned char>(std::lround(a + (b - a) * f));
}

/// Fills visual samples [from, to) of `pWaveform` from rekordbox's columns.
/// Where a visual sample is narrower than a column (the scrolling waveform,
/// 441 a second against 150) it is interpolated; where it is wider (the
/// overview) it takes the loudest column it covers, as the analyzer's
/// overview takes the loudest audio.
void fill(Waveform* pWaveform,
        double audioSampleRate,
        const std::vector<WaveformColumn>& columns,
        double rekordboxOffset,
        int from,
        int to) {
    const double audioVisualRatio = pWaveform->getAudioVisualRatio();
    if (audioVisualRatio <= 0) {
        return;
    }
    const double visualRate = audioSampleRate / audioVisualRatio;
    const int count = static_cast<int>(columns.size());
    if (visualRate <= 0 || count == 0) {
        return;
    }
    constexpr double kColumnsPerSecond = mixxx::rekordbox::kWaveformColumnsPerSecond;
    WaveformData* pData = pWaveform->data();
    for (int v = from; v < to; ++v) {
        const double p0 = (v / visualRate + rekordboxOffset) * kColumnsPerSecond;
        const double p1 = ((v + 1) / visualRate + rekordboxOffset) * kColumnsPerSecond;
        WaveformColumn column;
        if (p1 - p0 <= 1.0) {
            if (p0 >= 0 && p0 < count) {
                const int i = static_cast<int>(p0);
                const double f = p0 - i;
                const WaveformColumn& a = columns[i];
                const WaveformColumn& b = columns[std::min(i + 1, count - 1)];
                column.low = lerp(a.low, b.low, f);
                column.mid = lerp(a.mid, b.mid, f);
                column.high = lerp(a.high, b.high, f);
                column.all = lerp(a.all, b.all, f);
            }
        } else {
            const int i0 = std::max(0, static_cast<int>(std::floor(p0)));
            const int i1 = std::min(count, static_cast<int>(std::ceil(p1)));
            for (int i = i0; i < i1; ++i) {
                column.low = std::max(column.low, columns[i].low);
                column.mid = std::max(column.mid, columns[i].mid);
                column.high = std::max(column.high, columns[i].high);
                column.all = std::max(column.all, columns[i].all);
            }
        }
        // Rekordbox's waveform is mono; Bite DJ's is left/right interleaved.
        for (int channel = 0; channel < 2; ++channel) {
            WaveformData& data = pData[2 * v + channel];
            data.filtered.low = column.low;
            data.filtered.mid = column.mid;
            data.filtered.high = column.high;
            data.filtered.all = column.all;
        }
    }
}

/// Advances `pWaveform` from `*pDone` visual samples to `fraction` of it.
/// Returns whether anything was filled.
bool advance(Waveform* pWaveform,
        double audioSampleRate,
        int* pDone,
        const std::vector<WaveformColumn>& columns,
        double rekordboxOffset,
        double fraction) {
    const int dataSize = pWaveform->getDataSize();
    const int visualSamples = dataSize / 2;
    const int target = fraction >= 1.0
            ? visualSamples
            : std::clamp(static_cast<int>(std::ceil(fraction * visualSamples)),
                      0,
                      visualSamples);
    if (target <= *pDone) {
        return false;
    }
    fill(pWaveform, audioSampleRate, columns, rekordboxOffset, *pDone, target);
    *pDone = target;
    pWaveform->setCompletion(target == visualSamples ? dataSize : 2 * target);
    return true;
}

} // anonymous namespace

RekordboxWaveform::RekordboxWaveform() {
    m_timer.setInterval(kTickMs);
    QObject::connect(&m_timer, &QTimer::timeout, &m_timer, [this] { tick(); });
}

// static
RekordboxWaveform& RekordboxWaveform::instance() {
    // Never destroyed: its QTimer must not outlive the QApplication's
    // teardown in a static destructor.
    static RekordboxWaveform* s_pInstance = new RekordboxWaveform;
    return *s_pInstance;
}

// static
bool RekordboxWaveform::isRekordbox(const ConstWaveformPointer& pWaveform) {
    return pWaveform && pWaveform->getVersion() == kVersion;
}

// static
bool RekordboxWaveform::attach(const TrackPointer& pTrack, const QString& anlzPath) {
    if (!pTrack) {
        return false;
    }
    const mixxx::audio::SampleRate sampleRate = pTrack->getSampleRate();
    const double duration = pTrack->getDuration();
    if (!sampleRate.isValid() || duration <= 0) {
        return false;
    }
    auto pColumns = std::make_shared<std::vector<WaveformColumn>>();
    try {
        *pColumns = mixxx::rekordbox::readScrollWaveform(anlzPath);
    } catch (const std::exception& error) {
        qWarning() << "Could not read the Rekordbox waveform for" << anlzPath << error.what();
        return false;
    }
    if (pColumns->empty()) {
        return false;
    }

    Reveal reveal;
    reveal.pTrack = pTrack;
    reveal.location = pTrack->getLocation();
    reveal.audioSampleRate = sampleRate.value();
    if (!makeWaveforms(&reveal, duration)) {
        return false;
    }
    reveal.pColumns = std::move(pColumns);
    reveal.rekordboxOffset =
            mixxx::rekordbox::timingOffsetForFile(reveal.location) / 1000.0;
    reveal.age.start();

    pTrack->setWaveform(reveal.pWaveform);
    pTrack->setWaveformSummary(reveal.pSummary);
    qDebug() << "RekordboxWaveform: attached" << reveal.pColumns->size()
             << "columns to" << reveal.location;
    instance().start(std::move(reveal));
    return true;
}

// static
bool RekordboxWaveform::makeWaveforms(Reveal* pReveal, double duration) {
    // The duration a load starts with is the file's metadata, rounded to the
    // millisecond. Sized from it, the waveform can come out a few frames
    // longer than the audio the deck opens, and the overview then finds one
    // column too many ("Track duration has changed since last analysis").
    // Half a millisecond short is never longer; a few frames short is
    // invisible. The deck's exact duration replaces it when it opens the
    // file (tick()).
    const double sampleRate = pReveal->audioSampleRate;
    const auto frameLength =
            static_cast<SINT>(std::floor(std::max(0.0, duration - 0.0005) * sampleRate));
    if (sampleRate <= 0 || frameLength <= 0) {
        return false;
    }
    auto pWaveform = WaveformPointer::create(
            static_cast<int>(sampleRate), frameLength, kWaveformVisualSampleRate, -1);
    auto pSummary = WaveformPointer::create(static_cast<int>(sampleRate),
            frameLength,
            kWaveformVisualSampleRate,
            kSummaryVisualSamples);
    if (pWaveform->getDataSize() <= 0 || pSummary->getDataSize() <= 0) {
        return false;
    }
    for (const auto& pEach : {pWaveform, pSummary}) {
        pEach->setVersion(kVersion);
        pEach->setDescription(QStringLiteral("rekordbox scrolling waveform (ANLZ .EXT)"));
    }
    pReveal->duration = duration;
    pReveal->pWaveform = std::move(pWaveform);
    pReveal->pSummary = std::move(pSummary);
    pReveal->waveformDone = 0;
    pReveal->summaryDone = 0;
    return true;
}

// static
bool RekordboxWaveform::detach(const TrackPointer& pTrack) {
    if (!pTrack || !isRekordbox(pTrack->getWaveform())) {
        return false;
    }
    pTrack->setWaveform(ConstWaveformPointer());
    pTrack->setWaveformSummary(ConstWaveformPointer());
    // The reveal notices on its next tick that the track no longer shows it.
    return true;
}

void RekordboxWaveform::start(Reveal reveal) {
    // Another reveal of the same track is for a waveform it no longer shows.
    const auto pTrack = reveal.pTrack.lock();
    m_reveals.erase(std::remove_if(m_reveals.begin(),
                            m_reveals.end(),
                            [&](const Reveal& other) {
                                return other.pTrack.lock() == pTrack;
                            }),
            m_reveals.end());
    m_reveals.push_back(std::move(reveal));
    // A file already in memory (loaded again, or on another deck) shows at
    // once rather than a tick later.
    tick();
    if (!m_reveals.empty() && !m_timer.isActive()) {
        m_timer.start();
    }
}

void RekordboxWaveform::tick() {
    for (auto it = m_reveals.begin(); it != m_reveals.end();) {
        const TrackPointer pTrack = it->pTrack.lock();
        if (!pTrack || pTrack->getWaveform().data() != it->pWaveform.data()) {
            // Gone, or switched to Bite DJ's analysis.
            it = m_reveals.erase(it);
            continue;
        }
        // The deck opening the file corrects the duration from the audio
        // itself. Size the waveform to that, so it lines up with the frames
        // the deck plays, and reveal it again from the start.
        const double duration = pTrack->getDuration();
        if (duration > 0 && duration != it->duration && makeWaveforms(&*it, duration)) {
            pTrack->setWaveform(it->pWaveform);
            pTrack->setWaveformSummary(it->pSummary);
        }
        double fraction;
        if (const auto loaded = mixxx::TrackPageCache::loadedFraction(it->location)) {
            it->seenReadAhead = true;
            fraction = *loaded;
        } else if (it->seenReadAhead || it->age.elapsed() >= kNoReadAheadMs) {
            // Unloaded, or never read in: there is nothing to wait for.
            fraction = 1.0;
        } else {
            // The deck reader has not opened the file yet.
            ++it;
            continue;
        }
        if (revealTo(&*it, pTrack, fraction)) {
            qDebug() << "RekordboxWaveform: revealed" << it->location << "in"
                     << it->age.elapsed() << "ms";
            it = m_reveals.erase(it);
        } else {
            ++it;
        }
    }
    if (m_reveals.empty()) {
        m_timer.stop();
    }
}

// static
bool RekordboxWaveform::revealTo(Reveal* pReveal, const TrackPointer& pTrack, double fraction) {
    const auto& columns = *pReveal->pColumns;
    // The scrolling renderers read the data every frame, so filling it is
    // enough for them.
    advance(pReveal->pWaveform.data(),
            pReveal->audioSampleRate,
            &pReveal->waveformDone,
            columns,
            pReveal->rekordboxOffset,
            fraction);
    // The overview draws into a pixmap as the completion grows, and is told
    // to look by the summary being set again.
    if (advance(pReveal->pSummary.data(),
                pReveal->audioSampleRate,
                &pReveal->summaryDone,
                columns,
                pReveal->rekordboxOffset,
                fraction)) {
        pTrack->setWaveformSummary(pReveal->pSummary);
    }
    return pReveal->waveformDone * 2 >= pReveal->pWaveform->getDataSize() &&
            pReveal->summaryDone * 2 >= pReveal->pSummary->getDataSize();
}

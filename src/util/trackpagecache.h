#pragma once

#include <QString>
#include <optional>
#include <utility>

namespace mixxx {

/// Bite DJ: decides which track files the page cache holds.
///
/// Every byte read from a track file stays in the page cache afterwards. On
/// a Pi 3 the kernel puts movable pages like those into the CMA pool first,
/// as long as the pool holds more than half the free memory. On 20261126.1 a
/// few loaded AIFFs (~50 MB each) and the files read before them left the pool
/// empty. Every vc4 buffer allocation (a GL texture, an FBO, a scanout buffer)
/// then had to migrate page cache out first (alloc_contig_range), and the GUI
/// thread blocked for seconds.
///
/// So the page cache holds exactly the files loaded on a deck, sampler or
/// preview deck, and holds them whole:
///
/// - **Kept** (Hold::Loaded, the deck reader while a track is loaded): the
///   whole file is read ahead into the cache when it is loaded
///   (POSIX_FADV_WILLNEED). Hot cues, loops and seeks all over the track then
///   never wait on the stick. It is dropped when the last deck unloads it.
///   The analyzer may read the whole file right after a load (Bite DJ's
///   waveform, silence detection), and then the read-ahead costs no extra
///   USB traffic: it moves the same bytes to the front, and the analyzer
///   reads from memory. Its progress (loadedFraction()) is what reveals
///   rekordbox's waveform on the deck (RekordboxWaveform).
/// - **Dropped** (Hold::Transient, the analyzer): every kDropIntervalMs while
///   it is read, and once more when the reader lets go, unless a deck has the
///   file loaded. An analysis reads a file once, so nothing is lost but the
///   kernel's current readahead window per pass.
///
/// That bounds the cache to the loaded tracks: four decks of AIFF is ~200 MB,
/// in ~900 MB of RAM. The cache stays reclaimable, so the kernel can still
/// evict it under memory pressure; a deck then reads from the stick as before.
///
/// The syscalls run on a background thread (SCHED_BATCH, nice 19), never on
/// the readers. The deck reader is SCHED_FIFO, a drop can wait for other CPUs
/// to drain their page lists, and a read-ahead waits for the drive.
/// acquire/release only take a mutex the background thread holds while it
/// copies a few paths.
///
/// At --log-level debug, each read-ahead and each pass that dropped anything
/// logs its MiB (cachestat(2)).
class TrackPageCache {
  public:
    static constexpr int kDropIntervalMs = 10000;

    enum class Hold {
        /// Loaded on a deck: read the whole file in, keep it.
        Loaded,
        /// Read once (analysis): keep it out of the cache.
        Transient,
    };

    /// A reader opened the file at `path`. Holds are counted per kind, so a
    /// deck and the analyzer, or two decks, can have the same file open.
    static void acquire(const QString& path, Hold hold);
    /// The reader closed it. Once no deck holds it, the file's cache is
    /// dropped right away.
    static void release(const QString& path, Hold hold);

    /// How much of the file at `path` the read-ahead has brought into memory,
    /// as a fraction of its size counted from the start: 0 while it waits its
    /// turn, 1 once it is all in. The read-ahead reads the file front to back
    /// and waits for every page, so everything before that point plays without
    /// touching the drive. Empty when no deck holds the file, i.e. nothing is
    /// reading it in. Cheap: a mutex and a hash lookup, no syscall.
    static std::optional<double> loadedFraction(const QString& path);
};

/// Holds `path` for its lifetime.
class TrackPageCacheGuard {
  public:
    TrackPageCacheGuard(QString path, TrackPageCache::Hold hold)
            : m_path(std::move(path)),
              m_hold(hold) {
        if (!m_path.isEmpty()) {
            TrackPageCache::acquire(m_path, m_hold);
        }
    }
    ~TrackPageCacheGuard() {
        if (!m_path.isEmpty()) {
            TrackPageCache::release(m_path, m_hold);
        }
    }
    TrackPageCacheGuard(const TrackPageCacheGuard&) = delete;
    TrackPageCacheGuard& operator=(const TrackPageCacheGuard&) = delete;

  private:
    const QString m_path;
    const TrackPageCache::Hold m_hold;
};

} // namespace mixxx

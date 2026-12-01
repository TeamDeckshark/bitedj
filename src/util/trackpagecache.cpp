#include "util/trackpagecache.h"

#include <QFile>
#include <QHash>
#include <QStringList>
#include <QtDebug>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <thread>

#if defined(__linux__)
#include <fcntl.h>
#include <linux/types.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <unistd.h>
#endif

#include "util/logging.h"
#include "util/rtscheduling.h"

namespace mixxx {

namespace {

#if defined(__linux__)
// cachestat(2), Linux 6.5. Only for the debug log's byte counts; the sysroot's
// headers may predate it. The number is the same on every architecture.
#ifndef __NR_cachestat
#define __NR_cachestat 451
#endif
struct CacheStatRange {
    __u64 off;
    __u64 len;
};
struct CacheStat {
    __u64 nr_cache;
    __u64 nr_dirty;
    __u64 nr_writeback;
    __u64 nr_evicted;
    __u64 nr_recently_evicted;
};

/// Bytes of `fd` in the page cache, or -1 if the kernel can't say.
qint64 cachedBytes(int fd) {
    CacheStatRange range{0, 0}; // len 0: to the end of the file
    CacheStat stat{};
    if (::syscall(__NR_cachestat, fd, &range, &stat, 0) != 0) {
        return -1;
    }
    return static_cast<qint64>(stat.nr_cache) * ::sysconf(_SC_PAGESIZE);
}
#endif

QString mib(qint64 bytes) {
    return QString::number(bytes / 1048576.0, 'f', 1);
}

/// Drops the clean cached pages of the file at `path`. Returns the bytes that
/// were cached before (only measured when `measure`), or -1 if unknown.
qint64 dropFile(const QString& path, bool measure) {
#if defined(__linux__)
    const int fd = ::open(QFile::encodeName(path).constData(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) {
        // Unplugged, or renamed: nothing left to drop, or nothing we can name.
        return -1;
    }
    const qint64 before = measure ? cachedBytes(fd) : -1;
    ::posix_fadvise(fd, 0, 0, POSIX_FADV_DONTNEED);
    ::close(fd);
    return before;
#else
    Q_UNUSED(path);
    Q_UNUSED(measure);
    return -1;
#endif
}

/// How far the read-ahead of one loaded file has got. Written by the
/// read-ahead thread, read by loadedFraction() (the waveform's reveal).
struct Progress {
    /// Bytes from the start of the file known to be in the page cache.
    std::atomic<qint64> done{0};
    /// The file's size; -1 until the read-ahead has opened it.
    std::atomic<qint64> size{-1};
};

/// Reads the whole file at `path` into the page cache. WILLNEED only starts
/// the reads, so this then waits for them by reading the file through, which
/// hits the cache for every page already in. That gives the debug log an
/// honest time, and means one drive is busy with one file at a time. Every
/// read moves `pProgress` on, so what is published is always a prefix the
/// cache holds.
void prefetchFile(const QString& path, bool measure, const std::shared_ptr<Progress>& pProgress) {
#if defined(__linux__)
    const auto start = std::chrono::steady_clock::now();
    const int fd = ::open(QFile::encodeName(path).constData(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) {
        // Gone, or unreadable: there is nothing to wait for, and the deck will
        // report the failure itself. Show the track whole.
        if (pProgress) {
            pProgress->size = 0;
        }
        return;
    }
    struct stat st{};
    const qint64 size = ::fstat(fd, &st) == 0 ? static_cast<qint64>(st.st_size) : -1;
    const qint64 before = measure ? cachedBytes(fd) : -1;
    if (pProgress) {
        pProgress->done = 0;
        pProgress->size = std::max<qint64>(size, 0);
    }
    ::posix_fadvise(fd, 0, 0, POSIX_FADV_WILLNEED);
    static char s_buffer[1 << 16];
    qint64 done = 0;
    ssize_t n;
    while ((n = ::read(fd, s_buffer, sizeof s_buffer)) > 0) {
        done += n;
        if (pProgress) {
            pProgress->done.store(done, std::memory_order_relaxed);
        }
    }
    if (pProgress) {
        // A read error ends the read-ahead early. The deck then reads what it
        // needs itself, so stop presenting the rest as pending.
        pProgress->done = pProgress->size.load();
    }
    const qint64 after = measure ? cachedBytes(fd) : -1;
    ::close(fd);
    if (measure) {
        const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now() - start)
                                .count();
        qDebug().nospace() << "TrackPageCache: read ahead " << path << ", "
                           << mib(size) << " MiB file, " << mib(before) << " -> "
                           << mib(after) << " MiB cached, in " << ms << " ms";
    }
#else
    Q_UNUSED(path);
    Q_UNUSED(measure);
    if (pProgress) {
        pProgress->size = 0;
    }
#endif
}

class Dropper {
  public:
    static Dropper& instance() {
        // Never destroyed: the thread may be stuck in open() on a dying stick,
        // and joining it at exit would hang the exit (the factory reset exits
        // Mixxx to restart it).
        static Dropper* s_pInstance = new Dropper;
        return *s_pInstance;
    }

    void acquire(const QString& path, TrackPageCache::Hold hold) {
        std::lock_guard lock(m_mutex);
        if (hold == TrackPageCache::Hold::Loaded) {
            if (m_loaded[path]++ == 0) {
                m_progress.insert(path, std::make_shared<Progress>());
                queueLocked(&m_prefetch, path);
            }
        } else {
            ++m_transient[path];
        }
        startLocked();
        m_wake.notify_one();
    }

    void release(const QString& path, TrackPageCache::Hold hold) {
        std::lock_guard lock(m_mutex);
        QHash<QString, int>& holds =
                hold == TrackPageCache::Hold::Loaded ? m_loaded : m_transient;
        auto it = holds.find(path);
        if (it != holds.end() && --it.value() <= 0) {
            holds.erase(it);
            if (hold == TrackPageCache::Hold::Loaded) {
                m_progress.remove(path);
            }
        }
        // Whether a deck still holds it is decided when the drop runs, so a
        // file reloaded in the meantime is not dropped from under the deck.
        queueLocked(&m_drop, path);
        startLocked();
        m_wake.notify_one();
    }

    std::optional<double> loadedFraction(const QString& path) {
        std::shared_ptr<Progress> pProgress;
        {
            std::lock_guard lock(m_mutex);
            pProgress = m_progress.value(path);
        }
        if (!pProgress) {
            return std::nullopt;
        }
        const qint64 size = pProgress->size.load();
        if (size < 0) {
            return 0.0; // queued behind another file
        }
        if (size == 0) {
            return 1.0;
        }
        return std::clamp(static_cast<double>(pProgress->done.load(std::memory_order_relaxed)) /
                        static_cast<double>(size),
                0.0,
                1.0);
    }

  private:
    Dropper() = default;

    static void queueLocked(QStringList* pList, const QString& path) {
        if (!pList->contains(path)) {
            pList->append(path);
        }
    }

    void startLocked() {
        if (!m_started) {
            m_started = true;
            std::thread([this] { run(); }).detach();
        }
    }

    void run() {
        mixxx::demoteCurrentThreadToBackground("TrackPageCache");
        const bool debug = Logging::enabled(LogLevel::Debug);
        std::unique_lock lock(m_mutex);
        auto nextPass = std::chrono::steady_clock::now() +
                std::chrono::milliseconds(TrackPageCache::kDropIntervalMs);
        while (true) {
            m_wake.wait_until(lock, nextPass, [this] {
                return !m_drop.isEmpty() || !m_prefetch.isEmpty();
            });
            // Drops first: they free memory, and they are quick.
            QStringList drop;
            QStringList released;
            if (std::chrono::steady_clock::now() >= nextPass) {
                drop = m_transient.keys();
                nextPass = std::chrono::steady_clock::now() +
                        std::chrono::milliseconds(TrackPageCache::kDropIntervalMs);
            }
            for (const QString& path : std::as_const(m_drop)) {
                queueLocked(&drop, path);
                released.append(path);
            }
            m_drop.clear();
            // Never a file a deck has loaded.
            drop.erase(std::remove_if(drop.begin(),
                               drop.end(),
                               [this](const QString& path) {
                                   return m_loaded.contains(path);
                               }),
                    drop.end());
            // One read-ahead per wake-up, so a drop or another load queued
            // meanwhile is not stuck behind a whole queue of files.
            QString prefetch;
            std::shared_ptr<Progress> pProgress;
            if (!m_prefetch.isEmpty()) {
                prefetch = m_prefetch.takeFirst();
                pProgress = m_progress.value(prefetch);
            }
            lock.unlock();
            dropAll(drop, released, debug);
            if (!prefetch.isEmpty()) {
                prefetchFile(prefetch, debug, pProgress);
            }
            lock.lock();
            // Unloaded while it was being read in: let go of it again.
            if (!prefetch.isEmpty() && !m_loaded.contains(prefetch)) {
                queueLocked(&m_drop, prefetch);
            }
        }
    }

    static void dropAll(const QStringList& paths, const QStringList& released, bool debug) {
        if (paths.isEmpty()) {
            return;
        }
        qint64 total = 0;
        int files = 0;
        const auto start = std::chrono::steady_clock::now();
        for (const QString& path : paths) {
            const qint64 bytes = dropFile(path, debug);
            if (bytes > 0) {
                total += bytes;
                ++files;
            }
        }
        if (debug && (total > 0 || !released.isEmpty())) {
            const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                    std::chrono::steady_clock::now() - start)
                                    .count();
            qDebug().nospace() << "TrackPageCache: dropped " << mib(total)
                               << " MiB of page cache from " << files << " of "
                               << paths.size() << " track file(s) in " << ms << " ms"
                               << (released.isEmpty()
                                                  ? QString()
                                                  : QStringLiteral(" (released: ") +
                                                          released.join(QStringLiteral(", ")) +
                                                          QLatin1Char(')'));
        }
    }

    std::mutex m_mutex;
    std::condition_variable m_wake;
    // Holders per file, by kind.
    QHash<QString, int> m_loaded;
    QHash<QString, int> m_transient;
    // Read-ahead progress per loaded file, while a deck holds it.
    QHash<QString, std::shared_ptr<Progress>> m_progress;
    // Work for the thread.
    QStringList m_prefetch;
    QStringList m_drop;
    bool m_started = false;
};

} // namespace

void TrackPageCache::acquire(const QString& path, Hold hold) {
    Dropper::instance().acquire(path, hold);
}

void TrackPageCache::release(const QString& path, Hold hold) {
    Dropper::instance().release(path, hold);
}

std::optional<double> TrackPageCache::loadedFraction(const QString& path) {
    return Dropper::instance().loadedFraction(path);
}

} // namespace mixxx

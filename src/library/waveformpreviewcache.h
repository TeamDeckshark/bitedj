#pragma once

#include <QCache>
#include <QElapsedTimer>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QThread>
#include <memory>

#include "preferences/usersettings.h"

class WaveformPreview;
class WaveformPreviewLoader;

/// Bite DJ: the previews the library's preview column shows (see
/// WaveformPreview), read in the background and kept for the tracks seen
/// most recently.
///
/// A row asks with get(); on a miss the preview is read on a worker thread
/// and previewLoaded() says when to paint it. One track is read at a time,
/// the most recently asked for first, so the rows on screen come first while
/// scrolling and a fast scroll does not queue up a drive's worth of reads.
/// Nothing is written: a drive without Bite DJ's analysis cache gets none
/// (FsAnalysisCache::getWaveSummaryForTrack()).
///
/// Lives on the GUI thread; Library creates the one instance.
class WaveformPreviewCache : public QObject {
    Q_OBJECT
  public:
    WaveformPreviewCache(UserSettingsPointer pConfig, QObject* pParent);
    ~WaveformPreviewCache() override;

    /// The one instance, or null when there is no Library (tests).
    static WaveformPreviewCache* tryInstance();

    /// The preview of the track at `location`, or null when it is not known
    /// yet or the track has none. A track not known yet is read in the
    /// background, and previewLoaded() is emitted once it has a preview.
    std::shared_ptr<const WaveformPreview> get(const QString& location);

  signals:
    void previewLoaded(const QString& location);

  private:
    struct Entry {
        std::shared_ptr<const WaveformPreview> pPreview;
        // When a track without a preview was looked at, to look again later:
        // it may have been analysed since.
        QElapsedTimer age;
    };

    void loadNext();
    void loaded(const QString& location, std::shared_ptr<const WaveformPreview> pPreview);

    QThread m_thread;
    WaveformPreviewLoader* m_pLoader;
    QCache<QString, Entry> m_entries;
    // Locations waiting to be read, the most recently asked for first.
    QStringList m_pending;
    QString m_loading;
};

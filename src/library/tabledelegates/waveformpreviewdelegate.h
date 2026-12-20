#pragma once

#include "library/tabledelegates/tableitemdelegate.h"

/// Bite DJ: draws the track's whole waveform in the library's preview column,
/// like rekordbox's preview column (see WaveformPreview). Used for that column
/// when there is no preview deck; with one, PreviewButtonDelegate draws the
/// waveform next to its play button with the same helpers.
class WaveformPreviewDelegate : public TableItemDelegate {
    Q_OBJECT
  public:
    explicit WaveformPreviewDelegate(QTableView* pTableView);
    ~WaveformPreviewDelegate() override = default;

    void paintItem(
            QPainter* painter,
            const QStyleOptionViewItem& option,
            const QModelIndex& index) const override;

    /// Paints the waveform of the track in the row of index into rect, if
    /// there is one yet. Nothing else is painted.
    static void paintWaveform(
            QPainter* painter,
            const QRect& rect,
            const QTableView* pTableView,
            const QModelIndex& index);

    /// Repaints pTableView shortly after a preview has been read in the
    /// background, once for all that arrive within a few tens of
    /// milliseconds, for as long as pContext lives.
    static void repaintOnPreviewLoaded(QObject* pContext, QTableView* pTableView);
};

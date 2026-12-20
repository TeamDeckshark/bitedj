#include "library/tabledelegates/waveformpreviewdelegate.h"

#include <QPainter>
#include <QTableView>
#include <QTimer>

#include "library/trackmodel.h"
#include "library/waveformpreview.h"
#include "library/waveformpreviewcache.h"
#include "moc_waveformpreviewdelegate.cpp"

namespace {

// Space kept clear around the waveform, so neighbouring rows stay apart.
constexpr int kVerticalMargin = 3;
constexpr int kHorizontalMargin = 2;
// Previews that arrive within this long of each other are painted in one
// repaint: a new screen of rows fills in a few repaints, not one per row.
constexpr int kRepaintBatchMs = 60;

} // namespace

WaveformPreviewDelegate::WaveformPreviewDelegate(QTableView* pTableView)
        : TableItemDelegate(pTableView) {
    repaintOnPreviewLoaded(this, pTableView);
}

// static
void WaveformPreviewDelegate::repaintOnPreviewLoaded(
        QObject* pContext, QTableView* pTableView) {
    if (auto* pCache = WaveformPreviewCache::tryInstance()) {
        // A preview that was read in the background is painted shortly after
        // it arrives, together with any that arrive meanwhile. Repainting the
        // visible rows saves finding the row, and is cheap: each preview
        // keeps its drawing (WaveformPreview::paint()).
        auto* pRepaint = new QTimer(pContext);
        pRepaint->setSingleShot(true);
        pRepaint->setInterval(kRepaintBatchMs);
        connect(pRepaint, &QTimer::timeout, pContext, [pTableView]() {
            pTableView->viewport()->update();
        });
        connect(pCache,
                &WaveformPreviewCache::previewLoaded,
                pRepaint,
                [pRepaint]() {
                    if (!pRepaint->isActive()) {
                        pRepaint->start();
                    }
                });
    }
}

void WaveformPreviewDelegate::paintItem(
        QPainter* painter,
        const QStyleOptionViewItem& option,
        const QModelIndex& index) const {
    paintItemBackground(painter, option, index);
    paintWaveform(painter, option.rect, m_pTableView, index);
}

// static
void WaveformPreviewDelegate::paintWaveform(
        QPainter* painter,
        const QRect& rect,
        const QTableView* pTableView,
        const QModelIndex& index) {
    auto* pCache = WaveformPreviewCache::tryInstance();
    auto* pTrackModel = dynamic_cast<TrackModel*>(pTableView->model());
    if (!pCache || !pTrackModel) {
        return;
    }
    const auto pPreview = pCache->get(pTrackModel->getTrackLocation(index));
    if (!pPreview) {
        return;
    }
    pPreview->paint(painter,
            rect.adjusted(kHorizontalMargin,
                    kVerticalMargin,
                    -kHorizontalMargin,
                    -kVerticalMargin));
}

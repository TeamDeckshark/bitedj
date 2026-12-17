#include "library/tabledelegates/waveformpreviewdelegate.h"

#include <QPainter>
#include <QTableView>

#include "library/trackmodel.h"
#include "library/waveformpreview.h"
#include "library/waveformpreviewcache.h"
#include "moc_waveformpreviewdelegate.cpp"

namespace {

// Space kept clear around the waveform, so neighbouring rows stay apart.
constexpr int kVerticalMargin = 3;
constexpr int kHorizontalMargin = 2;

} // namespace

WaveformPreviewDelegate::WaveformPreviewDelegate(QTableView* pTableView)
        : TableItemDelegate(pTableView) {
    repaintOnPreviewLoaded(this, pTableView);
}

// static
void WaveformPreviewDelegate::repaintOnPreviewLoaded(
        QObject* pContext, QTableView* pTableView) {
    if (auto* pCache = WaveformPreviewCache::tryInstance()) {
        // A preview that was read in the background is painted as it arrives.
        // Repainting the visible rows is cheap, and saves finding the row.
        connect(pCache,
                &WaveformPreviewCache::previewLoaded,
                pContext,
                [pTableView]() {
                    pTableView->viewport()->update();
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

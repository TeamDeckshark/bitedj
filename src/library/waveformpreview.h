#pragma once

#include <QByteArray>
#include <QColor>
#include <QImage>
#include <QString>
#include <cstdint>
#include <memory>
#include <vector>

class QPainter;
class QRect;
class Waveform;

/// Bite DJ: a small picture of a whole track's waveform, for the library's
/// preview column, drawn the way rekordbox and Pioneer players draw their
/// track previews: columns rising from the bottom, a dimmer back layer with a
/// brighter front layer over it.
///
/// It comes from, in order of preference:
///  - rekordbox's colour preview (ANLZ `PWV4`, in the `.EXT` next to the
///    track's `.DAT`): 1200 columns, six bytes each, of which bytes 3, 4 and 5
///    are the energy in the low, middle and high frequencies. The back layer is
///    as tall as the largest of the three and the front layer as the high
///    band; both take their colour from the three bands as red, green and
///    blue, the back layer dimmer. This is the rendering of Deep Symmetry's
///    beat-link (WaveformPreview), which matches what Pioneer players show.
///  - rekordbox's blue preview (ANLZ `PWAV`, in the `.DAT`): 400 columns, a
///    5-bit height under a 3-bit whiteness. Whiter columns are drawn in a
///    light cyan, the rest in blue, as beat-link does.
///  - Bite DJ's own waveform summary of the track, from the analysis cache on
///    its drive, with its low, middle and high bands treated like `PWV4`'s.
///
/// Reading only touches the few kilobytes a preview needs: the ANLZ reader
/// seeks from section header to section header instead of parsing the files.
/// Safe to build on any thread; paint on the GUI thread.
class WaveformPreview {
  public:
    /// rekordbox's preview for the track whose ANLZ `.DAT` is at `anlzPath`:
    /// the colour one if the `.EXT` has it, else the blue one from the `.DAT`.
    /// Null when there is neither, or the files cannot be read.
    static std::shared_ptr<const WaveformPreview> fromRekordbox(const QString& anlzPath);

    /// The preview drawn from a Bite DJ waveform summary. Null when it is empty.
    static std::shared_ptr<const WaveformPreview> fromSummary(const Waveform& summary);

    /// Built from the raw entries of a `PWV4` tag (six bytes per column) or a
    /// `PWAV` tag (one byte per column). Null when there are no columns.
    static std::shared_ptr<const WaveformPreview> fromColorEntries(const QByteArray& entries);
    static std::shared_ptr<const WaveformPreview> fromBlueEntries(const QByteArray& entries);

    /// Draws the preview into `rect`, filling its width and rising from its
    /// bottom edge. Where the rect is narrower than the preview, each pixel
    /// shows the tallest of the columns it covers, so peaks are not lost.
    /// The drawing is kept as an image and reused while the rect keeps its
    /// size, so repainting a screen of rows copies images instead of drawing
    /// every pixel column again. Paint from one thread only (the GUI's).
    void paint(QPainter* pPainter, const QRect& rect) const;

    int columnCount() const {
        return static_cast<int>(m_columns.size());
    }

    struct Column {
        std::uint8_t back = 0;
        std::uint8_t front = 0;
        QRgb backColor = 0;
        QRgb frontColor = 0;
    };

    const std::vector<Column>& columns() const {
        return m_columns;
    }

  private:
    /// Adds a column from its low, middle and high band energies, as `PWV4`
    /// stores them.
    void addBandColumn(int low, int mid, int high);
    /// Sets m_maxHeight from the columns. Returns false if all are flat.
    bool finish();
    /// Draws the columns into `rect`, one pixel column at a time.
    void draw(QPainter* pPainter, const QRect& rect) const;

    std::vector<Column> m_columns;
    // The tallest back layer: every column is scaled to it, as beat-link does.
    int m_maxHeight = 0;
    // The last drawing, for paint(). An image rather than a pixmap, as the
    // preview is built on a worker thread.
    mutable QImage m_image;
};

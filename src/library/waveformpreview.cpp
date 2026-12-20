#include "library/waveformpreview.h"

#include <QColor>
#include <QFile>
#include <QFileInfo>
#include <QPainter>
#include <QRect>
#include <algorithm>

#include "waveform/waveform.h"

namespace {

// The ANLZ section tags holding rekordbox's two track previews.
constexpr const char* kColorPreviewTag = "PWV4"; // in the .EXT
constexpr const char* kBluePreviewTag = "PWAV";  // in the .DAT
constexpr int kColorEntryBytes = 6;
// An ANLZ file has a dozen sections at most; stop well past that on a
// damaged file instead of walking it to the end.
constexpr int kMaxSections = 64;
// Common header of the file and of every section: fourcc, header length,
// total length (big-endian 32-bit).
constexpr int kAnlzHeaderBytes = 12;
// A preview needs no more columns than rekordbox's colour one has.
constexpr int kMaxColumns = 1200;

// beat-link's blue preview colours: whiter columns light cyan, the rest blue.
constexpr QRgb kBlueIntenseColor = qRgb(116, 246, 244);
constexpr QRgb kBlueNormalColor = qRgb(43, 89, 255);
constexpr int kBlueIntenseWhiteness = 5;
// Back layer colours are dimmer than front layer ones.
constexpr int kBackLevel = 191;
constexpr int kFrontLevel = 255;

quint32 bigEndian32(const char* pData) {
    const auto* p = reinterpret_cast<const unsigned char*>(pData);
    return (static_cast<quint32>(p[0]) << 24) | (static_cast<quint32>(p[1]) << 16) |
            (static_cast<quint32>(p[2]) << 8) | static_cast<quint32>(p[3]);
}

/// The data of the first `fourcc` section of the ANLZ file at `path`, that is
/// the bytes after its section header, and in `pHeader` the header itself.
/// Seeks from section header to section header, so only the headers and the
/// one section are read. Empty when there is no such section or the file is
/// not a readable ANLZ file.
QByteArray readAnlzSection(const QString& path, const char* fourcc, QByteArray* pHeader) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        return {};
    }
    const qint64 fileSize = file.size();
    const QByteArray fileHeader = file.read(kAnlzHeaderBytes);
    if (fileHeader.size() < kAnlzHeaderBytes || !fileHeader.startsWith("PMAI")) {
        return {};
    }
    qint64 position = bigEndian32(fileHeader.constData() + 4);
    for (int i = 0; i < kMaxSections && position + kAnlzHeaderBytes <= fileSize; ++i) {
        if (!file.seek(position)) {
            return {};
        }
        const QByteArray sectionHeader = file.read(kAnlzHeaderBytes);
        if (sectionHeader.size() < kAnlzHeaderBytes) {
            return {};
        }
        const qint64 headerBytes = bigEndian32(sectionHeader.constData() + 4);
        const qint64 sectionBytes = bigEndian32(sectionHeader.constData() + 8);
        if (headerBytes < kAnlzHeaderBytes || sectionBytes < headerBytes ||
                position + sectionBytes > fileSize) {
            return {};
        }
        if (sectionHeader.startsWith(fourcc)) {
            if (!file.seek(position)) {
                return {};
            }
            *pHeader = file.read(headerBytes);
            return file.read(sectionBytes - headerBytes);
        }
        position += sectionBytes;
    }
    return {};
}

} // namespace

// static
std::shared_ptr<const WaveformPreview> WaveformPreview::fromRekordbox(const QString& anlzPath) {
    if (!anlzPath.endsWith(QStringLiteral(".DAT"), Qt::CaseInsensitive)) {
        return nullptr;
    }
    const QString extPath = anlzPath.left(anlzPath.length() - 3) + QStringLiteral("EXT");
    if (QFileInfo::exists(extPath)) {
        // The PWV4 header holds the entry size after the common header.
        QByteArray header;
        const QByteArray entries = readAnlzSection(extPath, kColorPreviewTag, &header);
        if (header.size() >= kAnlzHeaderBytes + 4 &&
                bigEndian32(header.constData() + kAnlzHeaderBytes) == kColorEntryBytes) {
            if (auto pPreview = fromColorEntries(entries)) {
                return pPreview;
            }
        }
    }
    QByteArray header;
    return fromBlueEntries(readAnlzSection(anlzPath, kBluePreviewTag, &header));
}

// static
std::shared_ptr<const WaveformPreview> WaveformPreview::fromColorEntries(
        const QByteArray& entries) {
    auto pPreview = std::make_shared<WaveformPreview>();
    const int count = static_cast<int>(entries.size() / kColorEntryBytes);
    pPreview->m_columns.reserve(count);
    for (int i = 0; i < count; ++i) {
        const auto* pEntry = reinterpret_cast<const unsigned char*>(
                entries.constData() + i * kColorEntryBytes);
        pPreview->addBandColumn(pEntry[3], pEntry[4], pEntry[5]);
    }
    return pPreview->finish() ? pPreview : nullptr;
}

// static
std::shared_ptr<const WaveformPreview> WaveformPreview::fromBlueEntries(
        const QByteArray& entries) {
    auto pPreview = std::make_shared<WaveformPreview>();
    pPreview->m_columns.reserve(entries.size());
    for (const char byte : entries) {
        const auto value = static_cast<unsigned char>(byte);
        Column column;
        column.back = value & 0x1f;
        column.backColor = (value >> 5) >= kBlueIntenseWhiteness
                ? kBlueIntenseColor
                : kBlueNormalColor;
        pPreview->m_columns.push_back(column);
    }
    return pPreview->finish() ? pPreview : nullptr;
}

// static
std::shared_ptr<const WaveformPreview> WaveformPreview::fromSummary(const Waveform& summary) {
    // The summary interleaves the left and right channels.
    const int frames = summary.getDataSize() / 2;
    if (frames <= 0) {
        return nullptr;
    }
    auto pPreview = std::make_shared<WaveformPreview>();
    const int count = std::min(frames, kMaxColumns);
    pPreview->m_columns.reserve(count);
    for (int i = 0; i < count; ++i) {
        const int first = static_cast<int>(static_cast<qint64>(i) * frames / count);
        const int last = std::max(first + 1,
                static_cast<int>(static_cast<qint64>(i + 1) * frames / count));
        int low = 0;
        int mid = 0;
        int high = 0;
        for (int sample = 2 * first; sample < 2 * last; ++sample) {
            low = std::max(low, static_cast<int>(summary.getLow(sample)));
            mid = std::max(mid, static_cast<int>(summary.getMid(sample)));
            high = std::max(high, static_cast<int>(summary.getHigh(sample)));
        }
        pPreview->addBandColumn(low, mid, high);
    }
    return pPreview->finish() ? pPreview : nullptr;
}

void WaveformPreview::addBandColumn(int low, int mid, int high) {
    Column column;
    const int back = std::max({low, mid, high});
    column.back = static_cast<std::uint8_t>(back);
    column.front = static_cast<std::uint8_t>(high);
    if (back > 0) {
        column.backColor = qRgb(low * kBackLevel / back,
                mid * kBackLevel / back,
                high * kBackLevel / back);
        column.frontColor = qRgb(low * kFrontLevel / back,
                mid * kFrontLevel / back,
                high * kFrontLevel / back);
    }
    m_columns.push_back(column);
}

bool WaveformPreview::finish() {
    m_maxHeight = 0;
    for (const auto& column : m_columns) {
        m_maxHeight = std::max(m_maxHeight, static_cast<int>(column.back));
    }
    return m_maxHeight > 0;
}

void WaveformPreview::paint(QPainter* pPainter, const QRect& rect) const {
    if (columnCount() == 0 || rect.width() <= 0 || rect.height() <= 0 || m_maxHeight <= 0) {
        return;
    }
    const QPaintDevice* pDevice = pPainter->device();
    const qreal ratio = pDevice ? pDevice->devicePixelRatioF() : 1.0;
    const QSize pixelSize = rect.size() * ratio;
    if (m_image.size() != pixelSize || m_image.devicePixelRatio() != ratio) {
        QImage image(pixelSize, QImage::Format_ARGB32_Premultiplied);
        image.setDevicePixelRatio(ratio);
        image.fill(Qt::transparent);
        QPainter imagePainter(&image);
        draw(&imagePainter, QRect(QPoint(0, 0), rect.size()));
        imagePainter.end();
        m_image = std::move(image);
    }
    pPainter->drawImage(rect.topLeft(), m_image);
}

void WaveformPreview::draw(QPainter* pPainter, const QRect& rect) const {
    const int count = columnCount();
    const int width = rect.width();
    const int height = rect.height();
    if (count == 0 || width <= 0 || height <= 0 || m_maxHeight <= 0) {
        return;
    }
    const int bottom = rect.top() + height;
    for (int x = 0; x < width; ++x) {
        const int first = x * count / width;
        const int last = std::max(first + 1, (x + 1) * count / width);
        const Column* pTallest = &m_columns[first];
        for (int i = first + 1; i < last; ++i) {
            if (m_columns[i].back > pTallest->back) {
                pTallest = &m_columns[i];
            }
        }
        const int backHeight = pTallest->back * height / m_maxHeight;
        if (backHeight > 0) {
            pPainter->fillRect(rect.left() + x,
                    bottom - backHeight,
                    1,
                    backHeight,
                    QColor(pTallest->backColor));
        }
        const int frontHeight = pTallest->front * height / m_maxHeight;
        if (frontHeight > 0) {
            pPainter->fillRect(rect.left() + x,
                    bottom - frontHeight,
                    1,
                    frontHeight,
                    QColor(pTallest->frontColor));
        }
    }
}

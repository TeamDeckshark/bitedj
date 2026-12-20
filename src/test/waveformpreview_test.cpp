#include "library/waveformpreview.h"

#include <gtest/gtest.h>

#include <QByteArray>
#include <QFile>
#include <QImage>
#include <QPainter>
#include <QTemporaryDir>
#include <QtEndian>

namespace {

constexpr int kColorColumns = 1200;
constexpr int kBlueColumns = 400;

void appendBigEndian32(QByteArray* pBytes, quint32 value) {
    char buffer[4];
    qToBigEndian(value, buffer);
    pBytes->append(buffer, 4);
}

/// One ANLZ section: the common header (fourcc, header length, total
/// length), the tag's own header fields, then its data.
QByteArray section(const char* fourcc,
        const QList<quint32>& headerFields,
        const QByteArray& data) {
    const quint32 headerBytes = 12 + 4 * headerFields.size();
    QByteArray bytes(fourcc, 4);
    appendBigEndian32(&bytes, headerBytes);
    appendBigEndian32(&bytes, headerBytes + data.size());
    for (const quint32 field : headerFields) {
        appendBigEndian32(&bytes, field);
    }
    return bytes + data;
}

/// A whole ANLZ file: the 28-byte PMAI header, then the sections.
QByteArray anlzFile(const QByteArray& sections) {
    constexpr quint32 kFileHeaderBytes = 28;
    QByteArray bytes("PMAI", 4);
    appendBigEndian32(&bytes, kFileHeaderBytes);
    appendBigEndian32(&bytes, kFileHeaderBytes + sections.size());
    bytes.append(kFileHeaderBytes - bytes.size(), '\0');
    return bytes + sections;
}

QByteArray bluePreviewSection(const QByteArray& entries) {
    return section("PWAV", {static_cast<quint32>(entries.size()), 0x00100000}, entries);
}

QByteArray colorPreviewSection(const QByteArray& entries) {
    return section("PWV4", {6, static_cast<quint32>(entries.size() / 6), 0}, entries);
}

// A section the reader has to skip over to find the preview.
QByteArray otherSection() {
    return section("PPTH", {8}, QByteArray(8, 'x'));
}

void writeFile(const QString& path, const QByteArray& bytes) {
    QFile file(path);
    ASSERT_TRUE(file.open(QIODevice::WriteOnly));
    ASSERT_EQ(file.write(bytes), bytes.size());
}

class WaveformPreviewTest : public testing::Test {
  protected:
    void SetUp() override {
        ASSERT_TRUE(m_dir.isValid());
        m_datPath = m_dir.filePath(QStringLiteral("ANLZ0000.DAT"));
        m_extPath = m_dir.filePath(QStringLiteral("ANLZ0000.EXT"));
    }

    QTemporaryDir m_dir;
    QString m_datPath;
    QString m_extPath;
};

TEST_F(WaveformPreviewTest, ColorPreviewFromExt) {
    QByteArray entries;
    for (int i = 0; i < kColorColumns; ++i) {
        // Bytes 3, 4 and 5 are the low, middle and high band.
        const char entry[6] = {0, 0, 0, 30, 60, 90};
        entries.append(entry, 6);
    }
    // The first column is quiet, so it is drawn below the others.
    entries[3] = 10;
    entries[4] = 0;
    entries[5] = 0;
    writeFile(m_datPath, anlzFile(bluePreviewSection(QByteArray(kBlueColumns, '\x1f'))));
    writeFile(m_extPath, anlzFile(otherSection() + colorPreviewSection(entries)));

    const auto pPreview = WaveformPreview::fromRekordbox(m_datPath);
    ASSERT_NE(pPreview, nullptr);
    ASSERT_EQ(pPreview->columnCount(), kColorColumns);

    const auto& loud = pPreview->columns()[1];
    // The back layer is as tall as the loudest band, the front one as the high
    // band; both coloured red, green, blue by the bands, the back one dimmer.
    EXPECT_EQ(loud.back, 90);
    EXPECT_EQ(loud.front, 90);
    EXPECT_EQ(loud.backColor, qRgb(30 * 191 / 90, 60 * 191 / 90, 191));
    EXPECT_EQ(loud.frontColor, qRgb(30 * 255 / 90, 60 * 255 / 90, 255));

    const auto& quiet = pPreview->columns()[0];
    EXPECT_EQ(quiet.back, 10);
    EXPECT_EQ(quiet.front, 0);
    EXPECT_EQ(quiet.backColor, qRgb(191, 0, 0));
}

TEST_F(WaveformPreviewTest, BluePreviewWithoutExt) {
    QByteArray entries(kBlueColumns, '\x1f');
    // Height 31 with whiteness 5 and up is drawn whiter.
    entries[0] = static_cast<char>((5 << 5) | 31);
    entries[1] = static_cast<char>((4 << 5) | 12);
    writeFile(m_datPath, anlzFile(otherSection() + bluePreviewSection(entries)));

    const auto pPreview = WaveformPreview::fromRekordbox(m_datPath);
    ASSERT_NE(pPreview, nullptr);
    ASSERT_EQ(pPreview->columnCount(), kBlueColumns);
    EXPECT_EQ(pPreview->columns()[0].back, 31);
    EXPECT_EQ(pPreview->columns()[0].backColor, qRgb(116, 246, 244));
    EXPECT_EQ(pPreview->columns()[1].back, 12);
    EXPECT_EQ(pPreview->columns()[1].backColor, qRgb(43, 89, 255));
    EXPECT_EQ(pPreview->columns()[1].front, 0);
}

TEST_F(WaveformPreviewTest, ExtWithoutColorPreviewFallsBackToBlue) {
    writeFile(m_datPath, anlzFile(bluePreviewSection(QByteArray(kBlueColumns, '\x1f'))));
    writeFile(m_extPath, anlzFile(otherSection()));

    const auto pPreview = WaveformPreview::fromRekordbox(m_datPath);
    ASSERT_NE(pPreview, nullptr);
    EXPECT_EQ(pPreview->columnCount(), kBlueColumns);
}

TEST_F(WaveformPreviewTest, NoPreviewInFiles) {
    writeFile(m_datPath, anlzFile(otherSection()));
    EXPECT_EQ(WaveformPreview::fromRekordbox(m_datPath), nullptr);
}

TEST_F(WaveformPreviewTest, MissingFile) {
    EXPECT_EQ(WaveformPreview::fromRekordbox(m_datPath), nullptr);
}

TEST_F(WaveformPreviewTest, NotAnAnlzFile) {
    writeFile(m_datPath, QByteArray(64, 'x'));
    EXPECT_EQ(WaveformPreview::fromRekordbox(m_datPath), nullptr);
}

TEST_F(WaveformPreviewTest, TruncatedSection) {
    QByteArray file = anlzFile(bluePreviewSection(QByteArray(kBlueColumns, '\x1f')));
    file.chop(100);
    writeFile(m_datPath, file);
    EXPECT_EQ(WaveformPreview::fromRekordbox(m_datPath), nullptr);
}

TEST_F(WaveformPreviewTest, SilentPreviewIsNone) {
    EXPECT_EQ(WaveformPreview::fromColorEntries(QByteArray(6 * kColorColumns, '\0')), nullptr);
    EXPECT_EQ(WaveformPreview::fromBlueEntries(QByteArray(kBlueColumns, '\0')), nullptr);
}

// The drawing kept between paints is the drawing: a repaint at the same size,
// and one after the column was resized, look as a first paint at that size.
TEST_F(WaveformPreviewTest, RepaintsMatchAFreshPaint) {
    QByteArray entries;
    for (int i = 0; i < kBlueColumns; ++i) {
        entries.append(static_cast<char>(0xe0 | (1 + i % 31)));
    }
    const auto pPreview = WaveformPreview::fromBlueEntries(entries);
    ASSERT_NE(pPreview, nullptr);

    const auto render = [](const WaveformPreview& preview, const QRect& rect) {
        QImage image(120, 40, QImage::Format_ARGB32_Premultiplied);
        image.fill(Qt::darkGray);
        QPainter painter(&image);
        preview.paint(&painter, rect);
        return image;
    };
    const QRect wide(5, 3, 100, 30);
    const QRect narrow(7, 4, 40, 20);

    const QImage first = render(*pPreview, wide);
    QImage background(first.size(), first.format());
    background.fill(Qt::darkGray);
    EXPECT_NE(first, background);
    EXPECT_EQ(render(*pPreview, wide), first);

    const auto pFresh = WaveformPreview::fromBlueEntries(entries);
    EXPECT_EQ(render(*pPreview, narrow), render(*pFresh, narrow));
    EXPECT_EQ(render(*pPreview, wide), first);
}

} // namespace

#include "skin/skintheme.h"

#include <gtest/gtest.h>

#include <QDir>
#include <QFile>
#include <QSignalSpy>
#include <QTemporaryDir>

#include "test/mixxxtest.h"

namespace {

const ConfigKey kThemeKey(QStringLiteral("[BiteDJ]"), QStringLiteral("theme"));
const ConfigKey kAccentKey(QStringLiteral("[BiteDJ]"), QStringLiteral("theme_accent"));

void writeFile(const QString& path, const QByteArray& contents) {
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile file(path);
    ASSERT_TRUE(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
    file.write(contents);
}

class SkinThemeTest : public MixxxTest {};

TEST_F(SkinThemeTest, DerivesEveryTokenFromTheAccent) {
    const auto palette = SkinTheme::derivePalette(QColor("#2d8ae0"));
    EXPECT_EQ(QStringLiteral("#2d8ae0"), palette.value("accent"));
    for (const char* token : {"accent_pressed",
                 "accent_text",
                 "accent_deep",
                 "accent_tint",
                 "panel_tint",
                 "field"}) {
        EXPECT_FALSE(palette.value(token).isEmpty()) << token;
    }
    // Pressed is darker, text is lighter than the accent.
    EXPECT_LT(QColor(palette.value("accent_pressed")).value(), QColor("#2d8ae0").value());
    EXPECT_GT(QColor(palette.value("accent_text")).lightness(), QColor("#2d8ae0").lightness());
    EXPECT_EQ(QStringLiteral("rgba(45, 138, 224, 0.14)"), palette.value("accent_tint"));
}

TEST_F(SkinThemeTest, PinnedColoursWinOverDerivedOnes) {
    const auto palette = SkinTheme::derivePalette(
            QColor("#c8661e"), {{QStringLiteral("field"), QColor("#123456")}});
    EXPECT_EQ(QStringLiteral("#123456"), palette.value("field"));
}

TEST_F(SkinThemeTest, FillsTokensLongestNameFirstAndLeavesUnknownOnes) {
    const QHash<QString, QString> tokens{
            {QStringLiteral("accent"), QStringLiteral("#111111")},
            {QStringLiteral("accent_pressed"), QStringLiteral("#222222")},
    };
    EXPECT_EQ(QStringLiteral("a: #111111; b: #222222; c: @nope;"),
            SkinTheme::applyTokens(
                    QStringLiteral("a: @accent; b: @accent_pressed; c: @nope;"), tokens));
    EXPECT_EQ(QStringLiteral("no tokens"),
            SkinTheme::applyTokens(QStringLiteral("no tokens"), tokens));
}

TEST_F(SkinThemeTest, StylesheetsWithoutAnInstanceGetTheDefaultPalette) {
    ASSERT_EQ(nullptr, SkinTheme::tryInstance());
    EXPECT_EQ(QStringLiteral("color: #c8661e; image: url(skin:icons/x.svg);"),
            SkinTheme::mapStyleSheet(
                    QStringLiteral("color: @accent; image: url(@icons/x.svg);")));
}

TEST_F(SkinThemeTest, ReadsAThemeAndRejectsOneWithoutAnAccent) {
    QTemporaryDir dir;
    ASSERT_TRUE(dir.isValid());
    writeFile(dir.filePath("good/theme.ini"),
            "[Theme]\nname=Sunset\n\n[Colors]\naccent=\"#e0533d\"\nfield=\"#0a0a0a\"\n");
    writeFile(dir.filePath("good/logo.png"), "png");
    writeFile(dir.filePath("bad/theme.ini"), "[Theme]\nname=Broken\n");

    const auto good = SkinTheme::readTheme(dir.filePath("good"), "good", false);
    ASSERT_TRUE(good.has_value());
    EXPECT_EQ(QStringLiteral("Sunset"), good->name);
    EXPECT_EQ(QColor("#e0533d"), good->accent);
    EXPECT_EQ(QColor("#0a0a0a"), good->pinned.value("field"));
    EXPECT_TRUE(good->logoPath.endsWith("logo.png"));

    EXPECT_FALSE(SkinTheme::readTheme(dir.filePath("bad"), "bad", false).has_value());
    EXPECT_FALSE(SkinTheme::readTheme(dir.filePath("missing"), "missing", false).has_value());
}

TEST_F(SkinThemeTest, ImportsValidThemesFromAStick) {
    QTemporaryDir stick;
    QTemporaryDir target;
    ASSERT_TRUE(stick.isValid() && target.isValid());
    writeFile(stick.filePath("BiteDJ/themes/My Theme/theme.ini"),
            "[Theme]\nname=Mine\n[Colors]\naccent=\"#33aa55\"\n");
    writeFile(stick.filePath("BiteDJ/themes/My Theme/logo.png"), "png");
    writeFile(stick.filePath("BiteDJ/themes/broken/theme.ini"), "[Theme]\nname=x\n");

    EXPECT_EQ(1, SkinTheme::importThemes({stick.path()}, target.path()));
    EXPECT_TRUE(QFile::exists(target.filePath("my-theme/theme.ini")));
    EXPECT_TRUE(QFile::exists(target.filePath("my-theme/logo.png")));
    EXPECT_FALSE(QDir(target.filePath("broken")).exists());
}

TEST_F(SkinThemeTest, SelectingAThemePersistsAndAsksForARebuild) {
    SkinTheme theme(config());
    EXPECT_EQ(&theme, SkinTheme::tryInstance());
    ASSERT_FALSE(theme.themes().isEmpty());
    EXPECT_EQ(QStringLiteral("orange"), theme.themes().first().id);
    EXPECT_EQ(QColor("#c8661e"), theme.accent());

    QSignalSpy palette(&theme, &SkinTheme::paletteChanged);
    theme.selectTheme(QStringLiteral("blue"));
    EXPECT_EQ(QStringLiteral("blue"), config()->getValueString(kThemeKey));
    EXPECT_EQ(QColor("#2d8ae0"), theme.accent());
    EXPECT_EQ(1, palette.count());
    EXPECT_TRUE(SkinTheme::mapStyleSheet(QStringLiteral("@accent")) ==
            QStringLiteral("#2d8ae0"));

    // Re-selecting the theme in use changes nothing.
    theme.selectTheme(QStringLiteral("blue"));
    EXPECT_EQ(1, palette.count());
}

TEST_F(SkinThemeTest, ACustomAccentOverridesTheThemeUntilAThemeIsPicked) {
    SkinTheme theme(config());
    theme.setCustomAccent(QColor("#33aa55"));
    EXPECT_TRUE(theme.hasCustomAccent());
    EXPECT_EQ(QStringLiteral("#33aa55"), config()->getValueString(kAccentKey));
    EXPECT_EQ(QStringLiteral("#33aa55"), SkinTheme::mapStyleSheet(QStringLiteral("@accent")));

    theme.selectTheme(QStringLiteral("orange"));
    EXPECT_FALSE(theme.hasCustomAccent());
    EXPECT_TRUE(config()->getValueString(kAccentKey).isEmpty());
}

TEST_F(SkinThemeTest, SeedsFromThePersistedSelection) {
    config()->set(kThemeKey, ConfigValue(QStringLiteral("purple")));
    config()->set(kAccentKey, ConfigValue(QStringLiteral("#ff0000")));
    SkinTheme theme(config());
    EXPECT_EQ(QStringLiteral("purple"), theme.selectedId());
    EXPECT_EQ(QColor("#ff0000"), theme.accent());
}

} // namespace

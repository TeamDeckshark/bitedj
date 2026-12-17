#include "skin/skintheme.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QRegularExpression>
#include <QSettings>
#include <algorithm>

#include "control/controlpushbutton.h"
#include "moc_skintheme.cpp"
#include "notifications/notifications.h"
#include "preferences/systemsettings.h"

namespace {

const QString kGroup = QStringLiteral("[BiteDJ]");
const ConfigKey kThemeKey(kGroup, QStringLiteral("theme"));
const ConfigKey kAccentKey(kGroup, QStringLiteral("theme_accent"));
const ConfigKey kImportKey(kGroup, QStringLiteral("theme_import"));

const QString kDefaultThemeId = QStringLiteral("orange");
const QString kUserPrefix = QStringLiteral("user:");
const QString kThemeFile = QStringLiteral("theme.ini");
const QString kLogoFile = QStringLiteral("logo.png");
// Where themes live on a USB stick, below its root.
const QString kUsbThemesDir = QStringLiteral("BiteDJ/themes");

// The accent the skin's own icons are drawn in. Themed copies swap it out.
const QString kIconAccent = QStringLiteral("#c8661e");
// And the accent text colour (glyphs on the accent tint, like on toggles).
const QString kIconAccentText = QStringLiteral("#f0a35e");
// Icons that carry the accent, and the solid-colour meter images.
const QStringList kAccentIcons{
        QStringLiteral("search_clear.svg"),
        QStringLiteral("library_checkbox_checked.svg"),
        QStringLiteral("knob.svg"),
        QStringLiteral("quantize_on.svg"),
        QStringLiteral("keylock_on.svg"),
        QStringLiteral("preview_pause_on.svg"),
};
const QSize kMeterSize(282, 9);

// The tokens, every one of which derivePalette() fills in. Order is the
// derivation order and does not matter to applyTokens().
const QStringList kTokens{
        QStringLiteral("accent"),
        QStringLiteral("accent_pressed"),
        QStringLiteral("accent_text"),
        QStringLiteral("accent_deep"),
        QStringLiteral("accent_tint"),
        QStringLiteral("panel_tint"),
        QStringLiteral("field"),
};

// The graphite the panels are drawn on, which the tinted surfaces lean on.
const QColor kPanel(0x0d, 0x0f, 0x12);

QColor mix(const QColor& a, const QColor& b, double amountOfA) {
    const double t = std::clamp(amountOfA, 0.0, 1.0);
    return QColor::fromRgbF(
            static_cast<float>(a.redF() * t + b.redF() * (1.0 - t)),
            static_cast<float>(a.greenF() * t + b.greenF() * (1.0 - t)),
            static_cast<float>(a.blueF() * t + b.blueF() * (1.0 - t)));
}

QString hex(const QColor& color) {
    return color.name(QColor::HexRgb);
}

QString rgba(const QColor& color, double alpha) {
    return QStringLiteral("rgba(%1, %2, %3, %4)")
            .arg(color.red())
            .arg(color.green())
            .arg(color.blue())
            .arg(alpha);
}

QString sanitizedFolder(const QString& name) {
    QString out;
    for (const QChar c : name.toLower()) {
        out.append((c.isLetterOrNumber() || c == QLatin1Char('-')) ? c : QLatin1Char('-'));
    }
    return out;
}

bool copyFile(const QString& from, const QString& to) {
    QFile::remove(to);
    return QFile::copy(from, to);
}

} // namespace

QAtomicPointer<SkinTheme> SkinTheme::s_pInstance = nullptr;

SkinTheme::SkinTheme(UserSettingsPointer pConfig)
        : m_pConfig(pConfig),
          // QDir joins: the settings path has no trailing slash on the board.
          m_builtInDir(QDir(pConfig->getResourcePath())
                          .filePath(QStringLiteral("skins/BiteDJ/themes"))),
          m_userDir(QDir(pConfig->getSettingsPath()).filePath(QStringLiteral("themes"))),
          m_cacheDir(QDir(pConfig->getSettingsPath())
                          .filePath(QStringLiteral("themes/.cache"))) {
    // Constructed by CoreServices before the skin parses: the parser fills
    // the stylesheet's tokens and the skin variables from here.
    m_selectedId = m_pConfig->getValueString(kThemeKey);
    if (m_selectedId.isEmpty()) {
        m_selectedId = kDefaultThemeId;
    }
    const QColor custom(m_pConfig->getValueString(kAccentKey));
    if (custom.isValid()) {
        m_customAccent = custom;
    }
    loadThemes();
    updatePalette();

    m_pCoImport = std::make_unique<ControlPushButton>(kImportKey);
    connect(m_pCoImport.get(),
            &ControlObject::valueChanged,
            this,
            [this](double value) {
                if (value > 0.0) {
                    importFromUsb();
                }
            });

    s_pInstance.storeRelease(this);
}

SkinTheme::~SkinTheme() {
    s_pInstance.storeRelease(nullptr);
}

// static
SkinTheme* SkinTheme::tryInstance() {
    return s_pInstance.loadAcquire();
}

// static
QColor SkinTheme::defaultAccent() {
    return QColor(kIconAccent);
}

// static
QHash<QString, QString> SkinTheme::derivePalette(
        const QColor& accentIn, const QHash<QString, QColor>& pinned) {
    const QColor accent = accentIn.isValid() ? accentIn : defaultAccent();
    QHash<QString, QString> palette;
    // Each derivation is tuned so the orange accent lands within a few steps
    // of the hand-picked values the orange theme pins.
    palette.insert(QStringLiteral("accent"), hex(accent));
    palette.insert(QStringLiteral("accent_pressed"), hex(accent.darker(145)));
    palette.insert(QStringLiteral("accent_text"), hex(mix(accent, Qt::white, 0.6)));
    palette.insert(QStringLiteral("accent_deep"), hex(mix(accent, Qt::black, 0.29)));
    palette.insert(QStringLiteral("accent_tint"), rgba(accent, 0.14));
    palette.insert(QStringLiteral("panel_tint"), hex(mix(accent, kPanel, 0.08)));
    palette.insert(QStringLiteral("field"), hex(mix(accent, Qt::black, 0.07)));

    for (auto it = pinned.cbegin(); it != pinned.cend(); ++it) {
        if (palette.contains(it.key()) && it.value().isValid()) {
            palette.insert(it.key(),
                    it.value().alpha() < 255
                            ? rgba(it.value(), it.value().alphaF())
                            : hex(it.value()));
        }
    }
    return palette;
}

// static
QString SkinTheme::applyTokens(
        const QString& text, const QHash<QString, QString>& tokens) {
    if (!text.contains(QLatin1Char('@'))) {
        return text;
    }
    // Greedy [a-z0-9_]+, so the whole name is matched before the lookup.
    static const QRegularExpression kToken(QStringLiteral("@([a-z][a-z0-9_]*)"));
    QString out;
    out.reserve(text.size());
    qsizetype last = 0;
    auto it = kToken.globalMatch(text);
    while (it.hasNext()) {
        const QRegularExpressionMatch match = it.next();
        const auto value = tokens.constFind(match.captured(1));
        if (value == tokens.cend()) {
            continue;
        }
        out.append(QStringView(text).mid(last, match.capturedStart() - last));
        out.append(*value);
        last = match.capturedEnd();
    }
    out.append(QStringView(text).mid(last));
    return out;
}

// static
QString SkinTheme::mapStyleSheet(const QString& styleSheet) {
    if (!styleSheet.contains(QLatin1Char('@'))) {
        return styleSheet;
    }
    if (SkinTheme* pInstance = tryInstance()) {
        return applyTokens(styleSheet, pInstance->m_tokens);
    }
    QHash<QString, QString> tokens = derivePalette(defaultAccent());
    tokens.insert(QStringLiteral("icons"), QStringLiteral("skin:icons"));
    tokens.insert(QStringLiteral("logo"), QStringLiteral("skin:/images/bitedj_logo.png"));
    return applyTokens(styleSheet, tokens);
}

// static
QHash<QString, QString> SkinTheme::skinVariables() {
    if (SkinTheme* pInstance = tryInstance()) {
        return pInstance->m_variables;
    }
    return {
            {QStringLiteral("theme_field"),
                    derivePalette(defaultAccent()).value(QStringLiteral("field"))},
            {QStringLiteral("theme_icons"), QStringLiteral("skin:icons")},
    };
}

// static
std::optional<SkinTheme::Info> SkinTheme::readTheme(
        const QString& dir, const QString& id, bool builtIn) {
    const QString path = QDir(dir).filePath(kThemeFile);
    if (!QFileInfo::exists(path)) {
        return std::nullopt;
    }
    QSettings ini(path, QSettings::IniFormat);
    Info info;
    info.id = id;
    info.dir = dir;
    info.builtIn = builtIn;
    info.name = ini.value(QStringLiteral("Theme/name")).toString().trimmed();
    info.accent = QColor(ini.value(QStringLiteral("Colors/accent")).toString().trimmed());
    if (info.name.isEmpty() || !info.accent.isValid()) {
        return std::nullopt;
    }
    for (const QString& token : kTokens) {
        if (token == QStringLiteral("accent")) {
            continue;
        }
        const QString value = ini.value(QStringLiteral("Colors/") + token).toString().trimmed();
        const QColor color(value);
        if (color.isValid()) {
            info.pinned.insert(token, color);
        }
    }
    const QString logo = QDir(dir).filePath(kLogoFile);
    if (QFileInfo::exists(logo)) {
        info.logoPath = QFileInfo(logo).absoluteFilePath();
    }
    return info;
}

// static
int SkinTheme::importThemes(const QStringList& roots, const QString& targetDir) {
    int imported = 0;
    for (const QString& root : roots) {
        const QDir themesDir(QDir(root).filePath(kUsbThemesDir));
        const QFileInfoList entries =
                themesDir.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name);
        for (const QFileInfo& entry : entries) {
            const QString folder = sanitizedFolder(entry.fileName());
            if (folder.isEmpty() ||
                    !readTheme(entry.absoluteFilePath(), folder, false)) {
                continue;
            }
            const QString target = QDir(targetDir).filePath(folder);
            if (!QDir().mkpath(target)) {
                continue;
            }
            if (!copyFile(QDir(entry.absoluteFilePath()).filePath(kThemeFile),
                        QDir(target).filePath(kThemeFile))) {
                continue;
            }
            const QString logo = QDir(entry.absoluteFilePath()).filePath(kLogoFile);
            if (QFileInfo::exists(logo)) {
                copyFile(logo, QDir(target).filePath(kLogoFile));
            } else {
                QFile::remove(QDir(target).filePath(kLogoFile));
            }
            ++imported;
        }
    }
    return imported;
}

void SkinTheme::loadThemes() {
    m_themes.clear();
    QList<Info> builtIns;
    for (const QFileInfo& entry : QDir(m_builtInDir).entryInfoList(
                 QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name)) {
        if (auto info = readTheme(entry.absoluteFilePath(), entry.fileName(), true)) {
            builtIns.append(*info);
        }
    }
    // The default first, the rest as the folders sort.
    std::stable_partition(builtIns.begin(), builtIns.end(), [](const Info& info) {
        return info.id == kDefaultThemeId;
    });
    m_themes = builtIns;

    QList<Info> imported;
    for (const QFileInfo& entry : QDir(m_userDir).entryInfoList(
                 QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name)) {
        if (entry.fileName().startsWith(QLatin1Char('.'))) {
            continue;
        }
        if (auto info = readTheme(
                    entry.absoluteFilePath(), kUserPrefix + entry.fileName(), false)) {
            imported.append(*info);
        }
    }
    std::sort(imported.begin(), imported.end(), [](const Info& a, const Info& b) {
        return a.name.compare(b.name, Qt::CaseInsensitive) < 0;
    });
    m_themes.append(imported);
}

const SkinTheme::Info* SkinTheme::selectedTheme() const {
    for (const Info& info : m_themes) {
        if (info.id == m_selectedId) {
            return &info;
        }
    }
    for (const Info& info : m_themes) {
        if (info.id == kDefaultThemeId) {
            return &info;
        }
    }
    return m_themes.isEmpty() ? nullptr : &m_themes.first();
}

QColor SkinTheme::accent() const {
    if (m_customAccent.isValid()) {
        return m_customAccent;
    }
    const Info* pTheme = selectedTheme();
    return pTheme ? pTheme->accent : defaultAccent();
}

bool SkinTheme::updatePalette() {
    const Info* pTheme = selectedTheme();
    // A custom accent re-derives everything: the theme's pinned colours were
    // picked for its own accent and would clash with another.
    QHash<QString, QString> tokens = m_customAccent.isValid()
            ? derivePalette(m_customAccent)
            : derivePalette(accent(), pTheme ? pTheme->pinned : QHash<QString, QColor>{});
    QHash<QString, QString> variables{
            {QStringLiteral("theme_field"), tokens.value(QStringLiteral("field"))},
    };

    const QString icons = writeIconCache(tokens);
    tokens.insert(QStringLiteral("icons"), icons);
    variables.insert(QStringLiteral("theme_icons"), icons);
    tokens.insert(QStringLiteral("logo"),
            (pTheme && !pTheme->logoPath.isEmpty())
                    ? pTheme->logoPath
                    : QStringLiteral("skin:/images/bitedj_logo.png"));

    const bool changed = tokens != m_tokens || variables != m_variables;
    m_tokens = tokens;
    m_variables = variables;
    return changed;
}

QString SkinTheme::writeIconCache(const QHash<QString, QString>& palette) const {
    const QString accent = palette.value(QStringLiteral("accent"));
    const QString deep = palette.value(QStringLiteral("accent_deep"));
    const QString text = palette.value(QStringLiteral("accent_text"));
    // One folder per palette, so switching back and forth reuses the files
    // and a skin still holding the old paths never sees them change.
    const QString dir = QDir(m_cacheDir).filePath(accent.mid(1) + QLatin1Char('-') +
            deep.mid(1) + QLatin1Char('-') + text.mid(1));
    const QString fallback = QStringLiteral("skin:icons");
    if (!QDir().mkpath(dir)) {
        return fallback;
    }
    const QDir iconsDir(QDir(m_pConfig->getResourcePath())
                    .filePath(QStringLiteral("skins/BiteDJ/icons")));
    for (const QString& name : kAccentIcons) {
        const QString target = QDir(dir).filePath(name);
        if (QFileInfo::exists(target)) {
            continue;
        }
        QFile source(iconsDir.filePath(name));
        if (!source.open(QIODevice::ReadOnly)) {
            return fallback;
        }
        QString svg = QString::fromUtf8(source.readAll());
        svg.replace(kIconAccent, accent, Qt::CaseInsensitive);
        svg.replace(kIconAccentText, text, Qt::CaseInsensitive);
        QFile out(target);
        if (!out.open(QIODevice::WriteOnly | QIODevice::Truncate) ||
                out.write(svg.toUtf8()) < 0) {
            return fallback;
        }
    }
    const QList<std::pair<QString, QString>> meters{
            {QStringLiteral("effect_meter_fg.png"), accent},
            {QStringLiteral("effect_meter_bg.png"), deep},
    };
    for (const auto& [name, color] : meters) {
        const QString target = QDir(dir).filePath(name);
        if (QFileInfo::exists(target)) {
            continue;
        }
        QImage image(kMeterSize, QImage::Format_RGB32);
        image.fill(QColor(color));
        if (!image.save(target, "PNG")) {
            return fallback;
        }
    }
    return QFileInfo(dir).absoluteFilePath();
}

void SkinTheme::persist() {
    m_pConfig->set(kThemeKey, ConfigValue(m_selectedId));
    m_pConfig->set(kAccentKey,
            ConfigValue(m_customAccent.isValid() ? hex(m_customAccent) : QString()));
    // Flushed immediately: the unit is powered off at the wall and never runs
    // the exit-time save.
    m_pConfig->save();
}

void SkinTheme::selectTheme(const QString& id) {
    if (id == m_selectedId && !m_customAccent.isValid()) {
        return;
    }
    m_selectedId = id;
    m_customAccent = QColor();
    persist();
    emit themesChanged();
    if (updatePalette()) {
        emit paletteChanged();
    }
}

void SkinTheme::setCustomAccent(const QColor& color) {
    if (!color.isValid() || color == m_customAccent) {
        return;
    }
    m_customAccent = color;
    persist();
    emit themesChanged();
    if (updatePalette()) {
        emit paletteChanged();
    }
}

void SkinTheme::importFromUsb() {
    const QStringList roots = SystemSettings::usbMountPoints();
    Notifications* pNotifications = Notifications::tryInstance();
    if (roots.isEmpty()) {
        if (pNotifications) {
            pNotifications->publish(tr("No USB drive to import themes from"),
                    Notifications::Severity::Warning);
        }
        return;
    }
    const int imported = importThemes(roots, m_userDir);
    if (imported == 0) {
        if (pNotifications) {
            pNotifications->publish(tr("No themes in BiteDJ/themes on the USB drive"),
                    Notifications::Severity::Warning);
        }
        return;
    }
    loadThemes();
    emit themesChanged();
    // Re-importing the theme in use may have changed its colours or logo.
    if (updatePalette()) {
        emit paletteChanged();
    }
    if (pNotifications) {
        pNotifications->publish(tr("%n theme(s) imported", nullptr, imported),
                Notifications::Severity::Info);
    }
}

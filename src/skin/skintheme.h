#pragma once

#include <QAtomicPointer>
#include <QColor>
#include <QHash>
#include <QList>
#include <QObject>
#include <QString>
#include <QStringList>
#include <memory>
#include <optional>

#include "preferences/usersettings.h"

class ControlPushButton;

// Bite DJ: skin themes. A theme is one main colour (the accent) plus an
// optional start-up logo; every other theme colour (pressed, text, dark fills,
// tints) is derived from the accent, so a DJ only ever picks one colour. A
// theme file may still pin any derived colour exactly.
//
// The skin's stylesheet names those colours as @tokens (@accent,
// @accent_pressed, ...); mapStyleSheet() fills them in. It runs in the same
// pipeline as HighContrast and CharacterPriority (LegacySkinParser), before
// daylight mode inverts the result, so daylight mode keeps working on any
// theme. A few colours live outside the stylesheet (images, skin XML); those
// come through skinVariables() and a per-palette icon cache.
//
// Themes come from two places: the ones shipped in the skin
// (skins/BiteDJ/themes/<id>/theme.ini) and ones the DJ imports from a USB stick
// (<stick>/BiteDJ/themes/<id>/theme.ini, copied to <settings>/themes/<id>/).
// On top of the selected theme the DJ can pick any accent from the hue strip,
// which replaces the theme's accent and re-derives the rest.
//
// The selection is persisted in [BiteDJ],theme and [BiteDJ],theme_accent.
// Changing either emits paletteChanged(), which MixxxMainWindow answers by
// rebuilding the skin, the same way a waveform orientation change does.
class SkinTheme : public QObject {
    Q_OBJECT
  public:
    struct Info {
        // Built-ins: the folder name. Imported: "user:" + the folder name, so
        // an imported theme never shadows a shipped one of the same name.
        QString id;
        QString name;
        QString dir;
        bool builtIn = false;
        QColor accent;
        // Derived colours the theme file pins explicitly, by token name.
        QHash<QString, QColor> pinned;
        // Absolute path of the theme's logo.png, empty when it has none.
        QString logoPath;
    };

    explicit SkinTheme(UserSettingsPointer pConfig);
    ~SkinTheme() override;

    static SkinTheme* tryInstance();

    // The default (orange) accent, used when no theme is configured or the
    // configured one is gone.
    static QColor defaultAccent();

    // Every colour token the skin uses, derived from accent unless pinned.
    // Values are QSS colour strings ("#rrggbb" or "rgba(r, g, b, a)").
    static QHash<QString, QString> derivePalette(const QColor& accent,
            const QHash<QString, QColor>& pinned = {});

    // Replaces each @token in text that tokens names; unknown @words are left
    // alone. Longest-name match, so @accent never eats @accent_pressed.
    static QString applyTokens(const QString& text,
            const QHash<QString, QString>& tokens);

    // The stylesheet with the active theme's tokens filled in. With no
    // instance (stock skins, tests), the default palette and the skin's own
    // icons and logo.
    static QString mapStyleSheet(const QString& styleSheet);

    // Skin XML variables for the colours and images that are not in the
    // stylesheet: theme_field, theme_icons.
    static QHash<QString, QString> skinVariables();

    // Reads <dir>/theme.ini. Requires [Theme] name and [Colors] accent.
    static std::optional<Info> readTheme(
            const QString& dir, const QString& id, bool builtIn);

    // Copies every <root>/BiteDJ/themes/<folder>/ that holds a valid theme.ini
    // into targetDir/<folder>/ (theme.ini and logo.png only). Returns how many
    // themes were imported.
    static int importThemes(const QStringList& roots, const QString& targetDir);

    QList<Info> themes() const {
        return m_themes;
    }
    QString selectedId() const {
        return m_selectedId;
    }
    // The accent in effect: the custom one when set, else the theme's.
    QColor accent() const;
    bool hasCustomAccent() const {
        return m_customAccent.isValid();
    }

    // Selects a theme and drops any custom accent.
    void selectTheme(const QString& id);
    // Replaces the theme's accent; derived colours follow.
    void setCustomAccent(const QColor& color);
    // Imports themes from every mounted USB drive and reports the result on
    // the notification strip.
    void importFromUsb();

  signals:
    // The list of themes or the selection changed: pickers repaint.
    void themesChanged();
    // The palette or logo in effect changed: the skin has to be rebuilt.
    void paletteChanged();

  private:
    void loadThemes();
    const Info* selectedTheme() const;
    // Recomputes m_tokens and writes the themed icons for the palette in
    // effect. Returns whether anything the skin shows changed.
    bool updatePalette();
    QString writeIconCache(const QHash<QString, QString>& palette) const;
    void persist();

    static QAtomicPointer<SkinTheme> s_pInstance;

    UserSettingsPointer m_pConfig;
    QString m_builtInDir;
    QString m_userDir;
    QString m_cacheDir;
    QList<Info> m_themes;
    QString m_selectedId;
    QColor m_customAccent;
    QHash<QString, QString> m_tokens;
    QHash<QString, QString> m_variables;
    std::unique_ptr<ControlPushButton> m_pCoImport;
};

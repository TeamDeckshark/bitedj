#pragma once

#include <QList>
#include <QPushButton>
#include <QStringList>

#include "widget/wwidget.h"

class QDomNode;
class QHBoxLayout;
class SkinContext;

// Bite DJ: the theme chips on Settings > System, one per theme SkinTheme
// knows (shipped first, then imported from USB), each with a swatch of its
// accent. The selected theme is highlighted unless a custom accent from the
// strip beside it (WAccentPicker) is in effect.
//
// Built at runtime because imported themes are whatever the DJ copied in; it
// rebuilds on SkinTheme::themesChanged. Taps are hit-tested here like
// WSamplerDrive: on the touchscreen the chips never see a mouse event of their
// own (WWidget synthesizes touch -> mouse to *this* widget).
class WThemePicker : public WWidget {
    Q_OBJECT
  public:
    explicit WThemePicker(QWidget* parent = nullptr);
    ~WThemePicker() override;

    void setup(const QDomNode& node, const SkinContext& context);

  protected:
    void mousePressEvent(QMouseEvent* e) override;
    void mouseReleaseEvent(QMouseEvent* e) override;
    void resizeEvent(QResizeEvent* e) override;

  private slots:
    void rebuild();
    void onChipClicked();

  private:
    void clearChips();
    void applyElidedLabels();
    int chipIndexAt(const QPoint& globalPos) const;
    void selectAt(int index);

    QHBoxLayout* m_pLayout;
    QList<QPushButton*> m_chips;
    QStringList m_ids;
    QStringList m_labels;
    bool m_pressed;
};

// Bite DJ: the accent strip on Settings > System. A hue band at the theme
// saturation and brightness; tap or drag to preview a main colour, release to
// apply it (SkinTheme::setCustomAccent), which re-derives the other theme
// colours and rebuilds the skin. The marker sits on the accent in effect.
class WAccentPicker : public WWidget {
    Q_OBJECT
  public:
    explicit WAccentPicker(QWidget* parent = nullptr);
    ~WAccentPicker() override;

    void setup(const QDomNode& node, const SkinContext& context);

    // The accent for a hue, at the strip's fixed saturation and value.
    static QColor colorForHue(int hue);

  protected:
    void paintEvent(QPaintEvent* e) override;
    void mousePressEvent(QMouseEvent* e) override;
    void mouseMoveEvent(QMouseEvent* e) override;
    void mouseReleaseEvent(QMouseEvent* e) override;

  private:
    int hueAt(qreal x) const;
    qreal xForHue(int hue) const;
    QRectF bandRect() const;

    // -1 when not dragging; else the hue under the finger.
    int m_previewHue;
};

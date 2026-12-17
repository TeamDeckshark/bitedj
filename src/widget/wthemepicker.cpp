#include "widget/wthemepicker.h"

#include <QFontMetrics>
#include <QHBoxLayout>
#include <QLinearGradient>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>
#include <QSizePolicy>
#include <QStyle>

#include "moc_wthemepicker.cpp"
#include "skin/legacy/skincontext.h"
#include "skin/skintheme.h"

namespace {
const char* kChipObjectName = "ThemeChip";
const char* kSelectedProperty = "selected";
const QSize kSwatchSize(12, 12);
// The swatch on its own, when the chips are too narrow for names.
const QSize kSwatchOnlySize(18, 18);

// The strip's saturation and value: those of the default orange accent, so
// every hue lands at the same weight on the dark panels.
constexpr int kSaturation = 217;
constexpr int kValue = 200;

void restyle(QStyle* pStyle, QWidget* pWidget) {
    pStyle->unpolish(pWidget);
    pStyle->polish(pWidget);
}

QIcon swatch(const QColor& color) {
    // Drawn at the larger size; QIcon scales it down for the named chips.
    QPixmap pixmap(kSwatchOnlySize);
    pixmap.fill(color);
    return QIcon(pixmap);
}
} // namespace

WThemePicker::WThemePicker(QWidget* parent)
        : WWidget(parent),
          m_pLayout(new QHBoxLayout(this)),
          m_pressed(false) {
    setAttribute(Qt::WA_StyledBackground, true);
    m_pLayout->setContentsMargins(0, 0, 0, 0);
    m_pLayout->setSpacing(6);
    if (SkinTheme* pTheme = SkinTheme::tryInstance()) {
        connect(pTheme, &SkinTheme::themesChanged, this, &WThemePicker::rebuild);
    }
    rebuild();
}

WThemePicker::~WThemePicker() = default;

void WThemePicker::setup(const QDomNode& /*node*/, const SkinContext& /*context*/) {
    // No XML-side configuration; everything comes from SkinTheme.
}

void WThemePicker::clearChips() {
    // deleteLater, not delete: a rebuild can come from inside a chip's own
    // click handler (see WSamplerDrive::clearChildren).
    for (QPushButton* pChip : std::as_const(m_chips)) {
        pChip->setParent(nullptr);
        pChip->deleteLater();
    }
    m_chips.clear();
    m_ids.clear();
    m_labels.clear();
}

void WThemePicker::rebuild() {
    clearChips();
    SkinTheme* pTheme = SkinTheme::tryInstance();
    if (!pTheme) {
        return;
    }
    const QString selected = pTheme->hasCustomAccent() ? QString() : pTheme->selectedId();
    for (const SkinTheme::Info& info : pTheme->themes()) {
        auto* pChip = new QPushButton(info.name, this);
        pChip->setObjectName(kChipObjectName);
        pChip->setFocusPolicy(Qt::NoFocus);
        pChip->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        pChip->setIcon(swatch(info.accent));
        pChip->setIconSize(kSwatchSize);
        pChip->setProperty(kSelectedProperty, info.id == selected);
        connect(pChip, &QPushButton::clicked, this, &WThemePicker::onChipClicked);
        m_pLayout->addWidget(pChip);
        m_chips.append(pChip);
        m_ids.append(info.id);
        m_labels.append(info.name);
        restyle(style(), pChip);
    }
    applyElidedLabels();
}

void WThemePicker::resizeEvent(QResizeEvent* e) {
    WWidget::resizeEvent(e);
    applyElidedLabels();
}

void WThemePicker::applyElidedLabels() {
    // Names only when every one fits whole; otherwise every chip shows just a
    // larger swatch. A cut name ("Gra...") reads worse than a colour, and a
    // row mixing names and bare swatches reads as two kinds of control. On the
    // 800x480 panel the System page leaves the chips too narrow for names.
    // The inset is the #ThemeChip border and padding, the swatch and its gap.
    const int inset = 2 * 2 + 2 * 6 + kSwatchSize.width() + 6;
    bool allFit = !m_chips.isEmpty();
    for (int i = 0; i < m_chips.size() && allFit; ++i) {
        const QPushButton* pChip = m_chips.at(i);
        allFit = pChip->fontMetrics().horizontalAdvance(m_labels.at(i)) <=
                pChip->width() - inset;
    }
    for (int i = 0; i < m_chips.size(); ++i) {
        QPushButton* pChip = m_chips.at(i);
        pChip->setText(allFit ? m_labels.at(i) : QString());
        pChip->setIconSize(allFit ? kSwatchSize : kSwatchOnlySize);
    }
}

void WThemePicker::selectAt(int index) {
    if (index < 0 || index >= m_ids.size()) {
        return;
    }
    if (SkinTheme* pTheme = SkinTheme::tryInstance()) {
        // Emits themesChanged, which rebuilds the chips.
        pTheme->selectTheme(m_ids.at(index));
    }
}

void WThemePicker::mousePressEvent(QMouseEvent* e) {
    if (e->button() != Qt::LeftButton) {
        WWidget::mousePressEvent(e);
        return;
    }
    m_pressed = true;
    e->accept();
}

void WThemePicker::mouseReleaseEvent(QMouseEvent* e) {
    const bool pressed = m_pressed;
    m_pressed = false;
    if (pressed) {
        const int index = chipIndexAt(e->globalPosition().toPoint());
        if (index >= 0) {
            selectAt(index);
            e->accept();
            return;
        }
    }
    WWidget::mouseReleaseEvent(e);
}

void WThemePicker::onChipClicked() {
    // Desktop/mouse path only; the touchscreen goes through the release above.
    selectAt(m_chips.indexOf(qobject_cast<QPushButton*>(sender())));
}

int WThemePicker::chipIndexAt(const QPoint& globalPos) const {
    for (int i = 0; i < m_chips.size(); ++i) {
        const QPushButton* pChip = m_chips.at(i);
        if (pChip->rect().contains(pChip->mapFromGlobal(globalPos))) {
            return i;
        }
    }
    return -1;
}

WAccentPicker::WAccentPicker(QWidget* parent)
        : WWidget(parent),
          m_previewHue(-1) {
    setAttribute(Qt::WA_StyledBackground, true);
    if (SkinTheme* pTheme = SkinTheme::tryInstance()) {
        connect(pTheme, &SkinTheme::themesChanged, this, [this]() { update(); });
    }
}

WAccentPicker::~WAccentPicker() = default;

void WAccentPicker::setup(const QDomNode& /*node*/, const SkinContext& /*context*/) {
}

// static
QColor WAccentPicker::colorForHue(int hue) {
    return QColor::fromHsv(std::clamp(hue, 0, 359), kSaturation, kValue);
}

QRectF WAccentPicker::bandRect() const {
    // Inset so the marker's outline is never clipped at the ends.
    return QRectF(rect()).adjusted(4, 6, -4, -6);
}

int WAccentPicker::hueAt(qreal x) const {
    const QRectF band = bandRect();
    const qreal t = std::clamp((x - band.left()) / band.width(), 0.0, 1.0);
    return std::clamp(static_cast<int>(t * 359.0 + 0.5), 0, 359);
}

qreal WAccentPicker::xForHue(int hue) const {
    const QRectF band = bandRect();
    return band.left() + band.width() * hue / 359.0;
}

void WAccentPicker::paintEvent(QPaintEvent* /*e*/) {
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing, true);
    const QRectF band = bandRect();

    QLinearGradient gradient(band.topLeft(), band.topRight());
    for (int hue = 0; hue <= 360; hue += 30) {
        gradient.setColorAt(hue / 360.0, colorForHue(hue % 360));
    }
    QPainterPath path;
    path.addRoundedRect(band, 4, 4);
    painter.fillPath(path, gradient);

    int hue = m_previewHue;
    if (hue < 0) {
        SkinTheme* pTheme = SkinTheme::tryInstance();
        hue = pTheme ? pTheme->accent().hsvHue() : SkinTheme::defaultAccent().hsvHue();
    }
    if (hue < 0) {
        // An achromatic accent (the graphite theme) sits nowhere on the band.
        return;
    }
    // A white bar outlined in black reads on every hue.
    const qreal x = xForHue(hue);
    const QRectF marker(x - 4, rect().top() + 1, 8, rect().height() - 2);
    painter.setPen(QPen(Qt::black, 2));
    painter.setBrush(Qt::white);
    painter.drawRoundedRect(marker, 3, 3);
}

void WAccentPicker::mousePressEvent(QMouseEvent* e) {
    if (e->button() != Qt::LeftButton) {
        WWidget::mousePressEvent(e);
        return;
    }
    m_previewHue = hueAt(e->position().x());
    update();
    e->accept();
}

void WAccentPicker::mouseMoveEvent(QMouseEvent* e) {
    if (m_previewHue < 0) {
        WWidget::mouseMoveEvent(e);
        return;
    }
    m_previewHue = hueAt(e->position().x());
    update();
    e->accept();
}

void WAccentPicker::mouseReleaseEvent(QMouseEvent* e) {
    if (m_previewHue < 0) {
        WWidget::mouseReleaseEvent(e);
        return;
    }
    const int hue = hueAt(e->position().x());
    m_previewHue = -1;
    update();
    e->accept();
    // Applied on release only: each change rebuilds the whole skin, far too
    // heavy to run while the finger is still moving.
    if (SkinTheme* pTheme = SkinTheme::tryInstance()) {
        pTheme->setCustomAccent(colorForHue(hue));
    }
}

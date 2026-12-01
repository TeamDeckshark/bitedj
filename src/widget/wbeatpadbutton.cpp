#include "widget/wbeatpadbutton.h"

#include <QMouseEvent>
#include <QPaintEvent>
#include <QPainter>
#include <QPainterPath>
#include <algorithm>

#include "control/controlproxy.h"
#include "moc_wbeatpadbutton.cpp"
#include "skin/legacy/skincontext.h"
#include "widget/controlwidgetconnection.h"

namespace {

// Arrow column geometry, in unscaled skin pixels. The column takes a share of
// the pad's width between these bounds, so at the 480px floor (pads ~117px
// wide) each arrow is ~35x26: under the 44px floor, like the cue pads' clear
// badge, but a mis-hit here is one tap to undo and never acts on the track.
constexpr int kArrowColumnMin = 30;
constexpr int kArrowColumnMax = 44;
constexpr double kArrowColumnShare = 0.3;
constexpr int kArrowGlyph = 7;
constexpr int kDirectionGlyph = 6;
constexpr int kDirectionGap = 5;

const QString kKindLoop = QStringLiteral("loop");
const QString kKindJump = QStringLiteral("jump");

} // namespace

WBeatPadButton::WBeatPadButton(const QString& group, QWidget* pParent)
        : WPushButton(pParent),
          m_group(group),
          m_kind(mixxx::beatpad::Kind::Loop),
          m_pad(1),
          m_action(QStringLiteral("toggle")),
          m_pressedArrow(Arrow::None) {
}

void WBeatPadButton::setup(const QDomNode& node, const SkinContext& context) {
    WPushButton::setup(node, context);
    if (m_iNoStates < 2) {
        setStates(2);
    }
    setFocusPolicy(Qt::NoFocus);

    bool ok = false;
    const int pad = context.selectInt(node, QStringLiteral("Pad"), &ok);
    if (ok && pad >= 1 && pad <= mixxx::beatpad::kPadCount) {
        m_pad = pad;
    } else {
        SKIN_WARNING(node,
                context,
                QStringLiteral("BeatPadButton: Pad '%1' invalid")
                        .arg(context.selectString(node, QStringLiteral("Pad"))));
    }

    const QString kind = context.selectString(node, QStringLiteral("PadKind")).trimmed();
    if (kind.compare(kKindJump, Qt::CaseInsensitive) == 0) {
        m_kind = mixxx::beatpad::Kind::Jump;
    } else if (!kind.isEmpty() && kind.compare(kKindLoop, Qt::CaseInsensitive) != 0) {
        SKIN_WARNING(node,
                context,
                QStringLiteral("BeatPadButton: PadKind '%1' invalid").arg(kind));
    }

    if (m_kind == mixxx::beatpad::Kind::Loop) {
        const QString action =
                context.selectString(node, QStringLiteral("PadAction")).trimmed().toLower();
        if (action == QStringLiteral("activate") || action == QStringLiteral("roll")) {
            m_action = action;
        } else if (!action.isEmpty() && action != QStringLiteral("toggle")) {
            SKIN_WARNING(node,
                    context,
                    QStringLiteral("BeatPadButton: PadAction '%1' invalid").arg(action));
        }
    }

    m_pSize = make_parented<ControlProxy>(
            padKey(QStringLiteral("size")), this, ControlFlag::NoAssertIfMissing);
    m_pSize->connectValueChanged(this, [this](double) { update(); });
    m_pSizeUp = make_parented<ControlProxy>(
            padKey(QStringLiteral("size_up")), this, ControlFlag::NoAssertIfMissing);
    m_pSizeDown = make_parented<ControlProxy>(
            padKey(QStringLiteral("size_down")), this, ControlFlag::NoAssertIfMissing);

    auto* pLeftConnection = new ControlParameterWidgetConnection(this,
            getLeftClickConfigKey(),
            nullptr,
            ControlParameterWidgetConnection::DIR_FROM_WIDGET,
            ControlParameterWidgetConnection::EMIT_ON_PRESS_AND_RELEASE);
    addLeftConnection(pLeftConnection);

    if (m_kind == mixxx::beatpad::Kind::Loop) {
        auto* pDisplayConnection = new ControlParameterWidgetConnection(this,
                padKey(QStringLiteral("enabled")),
                nullptr,
                ControlParameterWidgetConnection::DIR_TO_WIDGET,
                ControlParameterWidgetConnection::EMIT_NEVER);
        addConnection(pDisplayConnection);
        setDisplayConnection(pDisplayConnection);
    }

    if (!context.selectNode(node, QStringLiteral("Connection")).isNull()) {
        SKIN_WARNING(node, context, QStringLiteral("Additional Connections are not allowed"));
    }
}

ConfigKey WBeatPadButton::padKey(const QString& suffix) const {
    return ConfigKey(m_group,
            QStringLiteral("%1_pad%2_%3")
                    .arg(mixxx::beatpad::controlPrefix(m_kind),
                            QString::number(m_pad),
                            suffix));
}

ConfigKey WBeatPadButton::getLeftClickConfigKey() const {
    if (m_kind == mixxx::beatpad::Kind::Jump) {
        return padKey(QStringLiteral("activate"));
    }
    if (m_action == QStringLiteral("roll")) {
        return ConfigKey(m_group, QStringLiteral("beatlooproll_pad%1_activate").arg(m_pad));
    }
    return padKey(m_action);
}

QString WBeatPadButton::kindName() const {
    return m_kind == mixxx::beatpad::Kind::Jump ? kKindJump : kKindLoop;
}

QString WBeatPadButton::sizeText() const {
    return m_pSize ? mixxx::beatpad::formatSize(m_pSize->get()) : QString();
}

QRect WBeatPadButton::arrowColumnRect() const {
    const double scale = const_cast<WBeatPadButton*>(this)->scaleFactor();
    const int width = std::clamp(static_cast<int>(rect().width() * kArrowColumnShare),
            static_cast<int>(kArrowColumnMin * scale),
            static_cast<int>(kArrowColumnMax * scale));
    return QRect(rect().right() - width + 1, rect().top(), width, rect().height());
}

QRect WBeatPadButton::labelRect() const {
    QRect label = rect();
    label.setRight(arrowColumnRect().left() - 1);
    return label;
}

QRect WBeatPadButton::upArrowRect() const {
    const QRect column = arrowColumnRect();
    return QRect(column.left(), column.top(), column.width(), column.height() / 2);
}

QRect WBeatPadButton::downArrowRect() const {
    const QRect column = arrowColumnRect();
    const int top = column.top() + column.height() / 2;
    return QRect(column.left(), top, column.width(), column.bottom() - top + 1);
}

WBeatPadButton::Arrow WBeatPadButton::arrowAt(const QPoint& pos) const {
    if (upArrowRect().contains(pos)) {
        return Arrow::Up;
    }
    if (downArrowRect().contains(pos)) {
        return Arrow::Down;
    }
    return Arrow::None;
}

bool WBeatPadButton::canStep(Arrow arrow) const {
    if (!m_pSize || arrow == Arrow::None) {
        return false;
    }
    const double size = m_pSize->get();
    return mixxx::beatpad::steppedSize(size, arrow == Arrow::Up ? 1 : -1) != size;
}

void WBeatPadButton::paintEvent(QPaintEvent* e) {
    WPushButton::paintEvent(e);

    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    const QColor foreground = palette().color(foregroundRole());

    const QRect label = labelRect();
    const QString text = sizeText();
    painter.setFont(font());
    painter.setPen(foreground);
    painter.drawText(label, Qt::AlignCenter, text);
    if (m_kind == mixxx::beatpad::Kind::Jump) {
        paintDirection(&painter, label);
    }

    const QRect column = arrowColumnRect();
    QColor rule = foreground;
    rule.setAlpha(70);
    painter.setPen(QPen(rule, 1.0));
    painter.drawLine(QPointF(column.left() + 0.5, column.top() + 4),
            QPointF(column.left() + 0.5, column.bottom() - 3));
    painter.drawLine(QPointF(column.left() + 4, column.center().y() + 0.5),
            QPointF(column.right() - 3, column.center().y() + 0.5));

    paintArrow(&painter, upArrowRect(), Arrow::Up);
    paintArrow(&painter, downArrowRect(), Arrow::Down);
}

void WBeatPadButton::paintDirection(QPainter* pPainter, const QRect& label) const {
    const double size = m_pSize ? m_pSize->get() : 0;
    if (size == 0) {
        return;
    }
    const double scale = const_cast<WBeatPadButton*>(this)->scaleFactor();
    const double glyph = kDirectionGlyph * scale;
    const double gap = kDirectionGap * scale;
    const QFontMetrics metrics(font());
    const double textWidth = metrics.horizontalAdvance(sizeText());
    const double cy = label.center().y() + 0.5;
    QPainterPath path;
    if (size < 0) {
        const double tip = label.center().x() - textWidth / 2 - gap - glyph;
        path.moveTo(tip, cy);
        path.lineTo(tip + glyph, cy - glyph);
        path.lineTo(tip + glyph, cy + glyph);
    } else {
        const double tip = label.center().x() + textWidth / 2 + gap + glyph;
        path.moveTo(tip, cy);
        path.lineTo(tip - glyph, cy - glyph);
        path.lineTo(tip - glyph, cy + glyph);
    }
    path.closeSubpath();
    pPainter->setPen(Qt::NoPen);
    pPainter->setBrush(palette().color(foregroundRole()));
    pPainter->drawPath(path);
}

void WBeatPadButton::paintArrow(QPainter* pPainter, const QRect& cell, Arrow arrow) const {
    QColor color = palette().color(foregroundRole());
    if (m_pressedArrow == arrow) {
        QColor fill = color;
        fill.setAlpha(60);
        pPainter->setPen(Qt::NoPen);
        pPainter->setBrush(fill);
        pPainter->drawRect(cell.adjusted(1, 0, 0, 0));
    }
    if (!canStep(arrow)) {
        color.setAlpha(60);
    }
    const double scale = const_cast<WBeatPadButton*>(this)->scaleFactor();
    const double half = kArrowGlyph * scale;
    const QPointF c = QRectF(cell).center();
    QPainterPath path;
    if (arrow == Arrow::Up) {
        path.moveTo(c.x(), c.y() - half * 0.6);
        path.lineTo(c.x() + half, c.y() + half * 0.5);
        path.lineTo(c.x() - half, c.y() + half * 0.5);
    } else {
        path.moveTo(c.x(), c.y() + half * 0.6);
        path.lineTo(c.x() + half, c.y() - half * 0.5);
        path.lineTo(c.x() - half, c.y() - half * 0.5);
    }
    path.closeSubpath();
    pPainter->setPen(Qt::NoPen);
    pPainter->setBrush(color);
    pPainter->drawPath(path);
}

void WBeatPadButton::mousePressEvent(QMouseEvent* e) {
    if (e->button() == Qt::LeftButton) {
        const Arrow arrow = arrowAt(e->pos());
        if (arrow != Arrow::None) {
            // The arrows are their own targets inside the pad: the press is
            // swallowed so the pad does not fire underneath it, and the step
            // happens on the press so the number changes under the finger.
            m_pressedArrow = arrow;
            ControlProxy* pStep = arrow == Arrow::Up ? m_pSizeUp.get() : m_pSizeDown.get();
            if (pStep) {
                pStep->set(1.0);
                pStep->set(0.0);
            }
            update();
            return;
        }
    } else if (e->button() == Qt::RightButton) {
        // No secondary function, and a right click must not fire the pad.
        return;
    }
    WPushButton::mousePressEvent(e);
}

void WBeatPadButton::mouseReleaseEvent(QMouseEvent* e) {
    if (m_pressedArrow != Arrow::None) {
        m_pressedArrow = Arrow::None;
        update();
        // Never fall through: the base class would emit a release for a
        // press it never saw.
        return;
    }
    if (e->button() == Qt::RightButton) {
        return;
    }
    WPushButton::mouseReleaseEvent(e);
}

bool WBeatPadButton::event(QEvent* e) {
    if ((e->type() == QEvent::Leave || e->type() == QEvent::WindowDeactivate ||
                e->type() == QEvent::Hide) &&
            m_pressedArrow != Arrow::None) {
        m_pressedArrow = Arrow::None;
        update();
    }
    return WPushButton::event(e);
}

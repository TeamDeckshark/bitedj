#pragma once

#include <QRect>
#include <QString>

#include "engine/controls/beatpadcontrol.h"
#include "util/parented_ptr.h"
#include "widget/wpushbutton.h"

class ControlProxy;

/// One pad slot of a deck on screen: `<BeatPadButton>`.
///
/// The body is the pad itself and fires the slot's control
/// (`beatloop_padN_toggle` / `_activate`, `beatlooproll_padN_activate`, or
/// `beatjump_padN_activate`), labelled with the amount it acts on. A column
/// of up/down arrows down its right edge steps that amount along
/// `mixxx::beatpad::stepLadder()`. Both are hit-tested here, not child
/// widgets: a child of a WWidget never sees a tap on the touchscreen.
///
/// Skin:
///   <Channel>1</Channel>
///   <Pad>1..8</Pad>
///   <PadKind>loop | jump</PadKind>
///   <PadAction>toggle | activate | roll</PadAction>   (loop only; toggle)
class WBeatPadButton : public WPushButton {
    Q_OBJECT
  public:
    WBeatPadButton(const QString& group, QWidget* pParent);

    void setup(const QDomNode& node, const SkinContext& context) override;

    ConfigKey getLeftClickConfigKey() const;

    /// The label and arrows, for tests.
    QString sizeText() const;
    QRect upArrowRect() const;
    QRect downArrowRect() const;

    Q_PROPERTY(QString kind READ kindName);
    QString kindName() const;

  protected:
    void paintEvent(QPaintEvent* e) override;
    void mousePressEvent(QMouseEvent* e) override;
    void mouseReleaseEvent(QMouseEvent* e) override;
    bool event(QEvent* e) override;

  private:
    enum class Arrow {
        None,
        Up,
        Down,
    };

    ConfigKey padKey(const QString& suffix) const;
    QRect arrowColumnRect() const;
    QRect labelRect() const;
    Arrow arrowAt(const QPoint& pos) const;
    bool canStep(Arrow arrow) const;
    void paintArrow(QPainter* pPainter, const QRect& cell, Arrow arrow) const;
    void paintDirection(QPainter* pPainter, const QRect& label) const;

    const QString m_group;
    mixxx::beatpad::Kind m_kind;
    int m_pad;
    QString m_action;
    Arrow m_pressedArrow;
    parented_ptr<ControlProxy> m_pSize;
    parented_ptr<ControlProxy> m_pSizeUp;
    parented_ptr<ControlProxy> m_pSizeDown;
};

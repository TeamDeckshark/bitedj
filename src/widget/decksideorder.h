#pragma once

#include <QList>
#include <QObject>
#include <QPointer>

class ControlProxy;
class QBoxLayout;
class QWidget;

/// Bite DJ: lays out one widget per deck in the order the controller's sides
/// drive them (see DeckLayer).
///
/// A skin `<WidgetGroup>` with `<DeckSideOrder>true</DeckSideOrder>` holds
/// exactly four children, decks 1 to 4 in that order, in a horizontal or
/// vertical layout. This puts the left side's deck ([BiteDJ],deck_left) first
/// and the right side's ([BiteDJ],deck_right) second, shows those two and
/// hides the other two, and does it again whenever either side moves.
///
/// Each child stays bound to its own deck for good; only its place in the
/// layout changes. That keeps one widget per deck instead of one per deck per
/// position, which is what a skin has to build to put an arbitrary deck in a
/// fixed position with visibility bindings alone. The children's visibility
/// belongs to this class: give them no `visible` connection of their own.
///
/// Without DeckLayer (stock, or a test that does not build one) the sides
/// read as 1 | 2.
class DeckSideOrder : public QObject {
    Q_OBJECT
  public:
    /// Takes |pGroup|'s current layout children as decks 1-4 and orders them
    /// at once. Does nothing (with a warning) unless the layout is a box
    /// layout of exactly four widgets. Owned by |pGroup|.
    explicit DeckSideOrder(QWidget* pGroup);

    /// The decks in the order they are laid out (1-based), for tests.
    QList<int> order() const;

  private:
    void apply();

    QPointer<QBoxLayout> m_pLayout;
    // Decks 1-4.
    QList<QWidget*> m_decks;
    ControlProxy* m_pLeft;
    ControlProxy* m_pRight;
};

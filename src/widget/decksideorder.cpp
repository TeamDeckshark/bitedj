#include "widget/decksideorder.h"

#include <QBoxLayout>
#include <QWidget>

#include "control/controlproxy.h"
#include "mixer/decklayer.h"
#include "moc_decksideorder.cpp"
#include "util/logger.h"

namespace {

const mixxx::Logger kLogger("DeckSideOrder");

constexpr int kNumDecks = 4;

int sideDeck(const ControlProxy* pSide, int fallback) {
    const int deck = static_cast<int>(pSide->get());
    return deck >= 1 && deck <= kNumDecks ? deck : fallback;
}

} // namespace

DeckSideOrder::DeckSideOrder(QWidget* pGroup)
        : QObject(pGroup),
          m_pLayout(qobject_cast<QBoxLayout*>(pGroup->layout())),
          m_pLeft(new ControlProxy(DeckLayer::kDeckLeftKey, this, ControlFlag::NoAssertIfMissing)),
          m_pRight(new ControlProxy(
                  DeckLayer::kDeckRightKey, this, ControlFlag::NoAssertIfMissing)) {
    if (m_pLayout) {
        for (int i = 0; i < m_pLayout->count(); ++i) {
            if (QWidget* pWidget = m_pLayout->itemAt(i)->widget()) {
                m_decks.append(pWidget);
            }
        }
    }
    if (!m_pLayout || m_decks.size() != kNumDecks || m_pLayout->count() != kNumDecks) {
        kLogger.warning() << pGroup->objectName()
                          << "needs a horizontal or vertical layout of exactly"
                          << kNumDecks << "widgets (decks 1-4); left as it is";
        m_decks.clear();
        return;
    }
    m_pLeft->connectValueChanged(this, [this](double) { apply(); });
    m_pRight->connectValueChanged(this, [this](double) { apply(); });
    apply();
}

QList<int> DeckSideOrder::order() const {
    QList<int> result;
    if (!m_pLayout) {
        return result;
    }
    for (int i = 0; i < m_pLayout->count(); ++i) {
        const int index = m_decks.indexOf(m_pLayout->itemAt(i)->widget());
        if (index >= 0) {
            result.append(index + 1);
        }
    }
    return result;
}

void DeckSideOrder::apply() {
    if (m_decks.isEmpty() || !m_pLayout) {
        return;
    }
    const int left = sideDeck(m_pLeft, 1);
    int right = sideDeck(m_pRight, 2);
    if (right == left) {
        // DeckLayer never allows it; keep two distinct decks on screen anyway.
        right = left == 2 ? 1 : 2;
    }
    QList<int> order = {left, right};
    for (int deck = 1; deck <= kNumDecks; ++deck) {
        if (deck != left && deck != right) {
            order.append(deck);
        }
    }
    // Hide before moving so a hidden deck never flashes into a shown slot.
    for (int i = 2; i < kNumDecks; ++i) {
        m_decks[order[i] - 1]->setVisible(false);
    }
    if (order != this->order()) {
        for (int i = 0; i < kNumDecks; ++i) {
            QWidget* pWidget = m_decks[order[i] - 1];
            m_pLayout->removeWidget(pWidget);
            m_pLayout->insertWidget(i, pWidget);
        }
    }
    for (int i = 0; i < 2; ++i) {
        m_decks[order[i] - 1]->setVisible(true);
    }
}

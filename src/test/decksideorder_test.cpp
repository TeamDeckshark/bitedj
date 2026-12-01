// DeckSideOrder: one widget per deck, laid out left side's deck first.
#include "widget/decksideorder.h"

#include <gtest/gtest.h>

#include <QCoreApplication>
#include <QHBoxLayout>
#include <QWidget>
#include <memory>

#include "control/controlobject.h"
#include "mixer/decklayer.h"
#include "test/mixxxtest.h"

namespace {

class DeckSideOrderTest : public MixxxTest {
  protected:
    void SetUp() override {
        m_pGroup = std::make_unique<QWidget>();
        auto* pLayout = new QHBoxLayout(m_pGroup.get());
        for (int deck = 1; deck <= 4; ++deck) {
            auto* pDeck = new QWidget();
            pDeck->setObjectName(QStringLiteral("deck%1").arg(deck));
            pLayout->addWidget(pDeck);
            m_decks.append(pDeck);
        }
    }

    void TearDown() override {
        m_pGroup.reset();
    }

    // The real DeckLayer, as on the device.
    void withDeckLayer() {
        m_pLayer = std::make_unique<DeckLayer>(config());
        ControlObject::set(DeckLayer::kFourDecksKey, 1.0);
    }

    void setSide(const ConfigKey& key, double deck) {
        ControlObject::set(key, deck);
        QCoreApplication::processEvents();
    }

    QList<bool> shown() const {
        QList<bool> result;
        for (const QWidget* pDeck : m_decks) {
            result.append(!pDeck->isHidden());
        }
        return result;
    }

    std::unique_ptr<DeckLayer> m_pLayer;
    std::unique_ptr<QWidget> m_pGroup;
    QList<QWidget*> m_decks;
};

TEST_F(DeckSideOrderTest, WithoutDeckLayerItIsOneTwo) {
    DeckSideOrder order(m_pGroup.get());
    EXPECT_EQ(QList<int>({1, 2, 3, 4}), order.order());
    EXPECT_EQ(QList<bool>({true, true, false, false}), shown());
}

TEST_F(DeckSideOrderTest, TheLeftSidesDeckComesFirst) {
    withDeckLayer();
    auto* pOrder = new DeckSideOrder(m_pGroup.get());
    EXPECT_EQ(QList<int>({1, 2, 3, 4}), pOrder->order());

    setSide(DeckLayer::kDeckLeftKey, 3);
    EXPECT_EQ(QList<int>({3, 2, 1, 4}), pOrder->order());
    EXPECT_EQ(QList<bool>({false, true, true, false}), shown());

    setSide(DeckLayer::kDeckRightKey, 4);
    EXPECT_EQ(QList<int>({3, 4, 1, 2}), pOrder->order());
    EXPECT_EQ(QList<bool>({false, false, true, true}), shown());
}

TEST_F(DeckSideOrderTest, SwappedSidesSwapTheWidgets) {
    withDeckLayer();
    auto* pOrder = new DeckSideOrder(m_pGroup.get());
    setSide(DeckLayer::kDeckRightKey, 3);
    setSide(DeckLayer::kDeckLeftKey, 2);
    setSide(DeckLayer::kDeckRightKey, 1);
    EXPECT_EQ(QList<int>({2, 1, 3, 4}), pOrder->order());
    EXPECT_EQ(QList<bool>({true, true, false, false}), shown());
}

TEST_F(DeckSideOrderTest, AGroupWithoutFourDecksIsLeftAlone) {
    delete m_decks.takeLast();
    DeckSideOrder order(m_pGroup.get());
    EXPECT_EQ(QList<bool>({true, true, true}), shown());
}

} // namespace

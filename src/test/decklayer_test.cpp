// Four decks on a two-deck controller (DeckLayer): the remap itself, the
// controls the skin binds, and what a mapping script sees across a switch.
#include "mixer/decklayer.h"

#include <gtest/gtest.h>

#include <QCoreApplication>
#include <QThread>
#include <memory>
#include <vector>

#include "control/controlobject.h"
#include "control/controlpotmeter.h"
#include "controllers/scripting/legacy/controllerscriptenginelegacy.h"
#include "test/mixxxtest.h"
#include "util/time.h"

namespace {

const QString kBiteDj = QStringLiteral("[BiteDJ]");
const QString kSkin = QStringLiteral("[Skin]");

constexpr int kThreeFour = DeckLayer::encodeLayer(3, 4);
constexpr int kThreeTwo = DeckLayer::encodeLayer(3, 2);
constexpr int kOneFour = DeckLayer::encodeLayer(1, 4);
constexpr int kTwoOne = DeckLayer::encodeLayer(2, 1);

// Bit N-1 for deck N, as namesDecks() / decksChangedBy() take them.
constexpr int deckBit(int deck) {
    return 1 << (deck - 1);
}

double controlValue(const QString& group, const QString& item) {
    QCoreApplication::processEvents();
    return ControlObject::get(ConfigKey(group, item));
}

} // namespace

TEST(DeckLayerMappingTest, TheEncodingRoundTripsAndOneTwoIsZero) {
    EXPECT_EQ(0, DeckLayer::encodeLayer(1, 2));
    for (int left = 1; left <= 4; ++left) {
        for (int right = 1; right <= 4; ++right) {
            const int layer = DeckLayer::encodeLayer(left, right);
            EXPECT_EQ(left, DeckLayer::leftDeck(layer));
            EXPECT_EQ(right, DeckLayer::rightDeck(layer));
        }
    }
}

TEST(DeckLayerMappingTest, LayerZeroIsTheIdentity) {
    EXPECT_EQ(QStringLiteral("[Channel1]"), DeckLayer::remapGroup("[Channel1]", 0));
    EXPECT_EQ(QStringLiteral("[Channel2]"), DeckLayer::remapGroup("[Channel2]", 0));
    EXPECT_EQ(1, DeckLayer::remapDeck(1, 0));
    EXPECT_EQ(2, DeckLayer::remapDeck(2, 0));
}

TEST(DeckLayerMappingTest, EachSideGoesToItsOwnDeck) {
    EXPECT_EQ(QStringLiteral("[Channel3]"), DeckLayer::remapGroup("[Channel1]", kThreeFour));
    EXPECT_EQ(QStringLiteral("[Channel4]"), DeckLayer::remapGroup("[Channel2]", kThreeFour));
    EXPECT_EQ(3, DeckLayer::remapDeck(1, kThreeFour));
    EXPECT_EQ(4, DeckLayer::remapDeck(2, kThreeFour));

    EXPECT_EQ(QStringLiteral("[Channel3]"), DeckLayer::remapGroup("[Channel1]", kThreeTwo));
    EXPECT_EQ(QStringLiteral("[Channel2]"), DeckLayer::remapGroup("[Channel2]", kThreeTwo));
    EXPECT_EQ(QStringLiteral("[Channel1]"), DeckLayer::remapGroup("[Channel1]", kOneFour));
    EXPECT_EQ(QStringLiteral("[Channel4]"), DeckLayer::remapGroup("[Channel2]", kOneFour));
    EXPECT_EQ(3, DeckLayer::remapDeck(1, kThreeTwo));
    EXPECT_EQ(2, DeckLayer::remapDeck(2, kThreeTwo));
}

TEST(DeckLayerMappingTest, SwappedSidesAreReplacedInOnePass) {
    EXPECT_EQ(QStringLiteral("[Channel2]"), DeckLayer::remapGroup("[Channel1]", kTwoOne));
    EXPECT_EQ(QStringLiteral("[Channel1]"), DeckLayer::remapGroup("[Channel2]", kTwoOne));
    EXPECT_EQ(QStringLiteral("[Channel2][Channel1]"),
            DeckLayer::remapGroup("[Channel1][Channel2]", kTwoOne));
    EXPECT_EQ(2, DeckLayer::remapDeck(1, kTwoOne));
    EXPECT_EQ(1, DeckLayer::remapDeck(2, kTwoOne));
}

TEST(DeckLayerMappingTest, DecksThreeAndFourAndEverythingElseStayPut) {
    // A mapping naming deck 3 itself keeps it.
    EXPECT_EQ(QStringLiteral("[Channel3]"), DeckLayer::remapGroup("[Channel3]", kThreeFour));
    EXPECT_EQ(QStringLiteral("[Channel4]"), DeckLayer::remapGroup("[Channel4]", kThreeFour));
    EXPECT_EQ(3, DeckLayer::remapDeck(3, kThreeFour));
    EXPECT_EQ(QStringLiteral("[Master]"), DeckLayer::remapGroup("[Master]", kThreeFour));
    EXPECT_EQ(QStringLiteral("[Sampler1]"), DeckLayer::remapGroup("[Sampler1]", kThreeFour));
    EXPECT_EQ(QStringLiteral("[Channel10]"), DeckLayer::remapGroup("[Channel10]", kThreeFour));
    EXPECT_EQ(QStringLiteral("[PreviewDeck1]"), DeckLayer::remapGroup("[PreviewDeck1]", kThreeFour));
}

TEST(DeckLayerMappingTest, TheDeckIsAlsoFoundInsideOtherGroupsAndItems) {
    // The filter knob, the EQs and the Beat FX channel select all name the
    // deck inside a key that is not the deck's own.
    EXPECT_EQ(QStringLiteral("[QuickEffectRack1_[Channel3]]"),
            DeckLayer::remapGroup("[QuickEffectRack1_[Channel1]]", kThreeFour));
    EXPECT_EQ(QStringLiteral("[EqualizerRack1_[Channel4]_Effect1]"),
            DeckLayer::remapGroup("[EqualizerRack1_[Channel2]_Effect1]", kThreeFour));
    const ConfigKey fxSelect(QStringLiteral("[EffectRack1_EffectUnit1]"),
            QStringLiteral("group_[Channel1]_enable"));
    EXPECT_EQ(ConfigKey(QStringLiteral("[EffectRack1_EffectUnit1]"),
                      QStringLiteral("group_[Channel3]_enable")),
            DeckLayer::remapKey(fxSelect, kThreeFour));
    EXPECT_TRUE(DeckLayer::namesDecks(fxSelect, deckBit(1)));
    EXPECT_FALSE(DeckLayer::namesDecks(fxSelect, deckBit(2) | deckBit(3)));
    EXPECT_FALSE(DeckLayer::namesDecks(ConfigKey("[Master]", "crossfader"), 0xf));
}

TEST(DeckLayerMappingTest, ASwitchChangesOnlyTheDecksASideMovedBetween) {
    EXPECT_EQ(deckBit(1) | deckBit(3), DeckLayer::decksChangedBy(0, kThreeTwo));
    EXPECT_EQ(deckBit(2) | deckBit(4), DeckLayer::decksChangedBy(kThreeTwo, kThreeFour));
    EXPECT_EQ(0, DeckLayer::decksChangedBy(kOneFour, kOneFour));
}

class DeckLayerTest : public MixxxTest {
  protected:
    void SetUp() override {
        for (int deck = 3; deck <= 4; ++deck) {
            m_controls.push_back(std::make_unique<ControlObject>(
                    ConfigKey(QStringLiteral("[Channel%1]").arg(deck), "play")));
        }
        for (const char* item : {"cue_deck1", "cue_deck3", "cue_deck4", "grid_deck2", "grid_deck4"}) {
            m_controls.push_back(std::make_unique<ControlObject>(
                    ConfigKey(kSkin, QString::fromLatin1(item))));
        }
        m_controls.push_back(std::make_unique<ControlObject>(
                ConfigKey("[Samplers]", "source_deck_index")));
        m_pLayer = std::make_unique<DeckLayer>(config());
    }

    void TearDown() override {
        m_pLayer.reset();
    }

    static ControlObject* co(const QString& group, const QString& item) {
        return ControlObject::getControl(ConfigKey(group, item));
    }

    // A tap on that end of the top bar.
    static void tap(const char* side) {
        ControlObject* pNext = co(kBiteDj, QStringLiteral("deck_%1_next").arg(side));
        pNext->set(1.0);
        pNext->set(0.0);
    }

    static double deck(const char* side) {
        return co(kBiteDj, QStringLiteral("deck_%1").arg(side))->get();
    }

    std::vector<std::unique_ptr<ControlObject>> m_controls;
    std::unique_ptr<DeckLayer> m_pLayer;
};

TEST_F(DeckLayerTest, TwoDecksByDefaultAndTheControllerCannotLeaveThem) {
    EXPECT_EQ(0.0, co(kBiteDj, "four_decks")->get());
    EXPECT_EQ(1.0, deck("left"));
    EXPECT_EQ(2.0, deck("right"));
    // Neither 3 nor 4 is on screen, and the other side's deck is taken, so a
    // tap has nowhere to go.
    tap("left");
    tap("right");
    co(kBiteDj, "deck_left")->set(3.0);
    co(kBiteDj, "deck_right")->set(1.0);
    EXPECT_EQ(1.0, deck("left"));
    EXPECT_EQ(2.0, deck("right"));
    EXPECT_EQ(0.0, co(kBiteDj, "deck_layer")->get());
}

TEST_F(DeckLayerTest, FourDecksIsPersistedAndUnlocksTheSides) {
    co(kBiteDj, "four_decks")->set(1.0);
    EXPECT_EQ(1, config()->getValue(DeckLayer::kFourDecksKey, 0));
    EXPECT_EQ(1.0, controlValue(kBiteDj, "controller_deck1"));
    EXPECT_EQ(1.0, controlValue(kBiteDj, "controller_deck2"));
    co(kBiteDj, "deck_left")->set(3.0);
    co(kBiteDj, "deck_right")->set(4.0);
    EXPECT_EQ(kThreeFour, co(kBiteDj, "deck_layer")->get());
    EXPECT_EQ(0.0, controlValue(kBiteDj, "controller_deck1"));
    EXPECT_EQ(0.0, controlValue(kBiteDj, "controller_deck2"));
    EXPECT_EQ(1.0, controlValue(kBiteDj, "controller_deck3"));
    EXPECT_EQ(1.0, controlValue(kBiteDj, "controller_deck4"));
}

TEST_F(DeckLayerTest, ATapCyclesThroughTheDecksTheOtherSideIsNotOn) {
    co(kBiteDj, "four_decks")->set(1.0);
    // Right on 2: the left side goes 1 -> 3 -> 4 -> 1, never 2.
    tap("left");
    EXPECT_EQ(3.0, deck("left"));
    EXPECT_EQ(kThreeTwo, co(kBiteDj, "deck_layer")->get());
    EXPECT_EQ(0.0, controlValue(kBiteDj, "controller_deck1"));
    EXPECT_EQ(1.0, controlValue(kBiteDj, "controller_deck2"));
    EXPECT_EQ(1.0, controlValue(kBiteDj, "controller_deck3"));
    tap("left");
    EXPECT_EQ(4.0, deck("left"));
    tap("left");
    EXPECT_EQ(1.0, deck("left"));

    // Left on 1: the right side goes 2 -> 3 -> 4 -> 2.
    tap("right");
    EXPECT_EQ(3.0, deck("right"));
    tap("right");
    EXPECT_EQ(4.0, deck("right"));
    EXPECT_EQ(kOneFour, co(kBiteDj, "deck_layer")->get());
    tap("right");
    EXPECT_EQ(2.0, deck("right"));
    EXPECT_EQ(1.0, deck("left"));
}

TEST_F(DeckLayerTest, TheSidesCanSwapButNeverShareADeck) {
    co(kBiteDj, "four_decks")->set(1.0);
    co(kBiteDj, "deck_right")->set(3.0);
    tap("left"); // 1 -> 2 (3 is taken)
    EXPECT_EQ(2.0, deck("left"));
    co(kBiteDj, "deck_right")->set(1.0);
    EXPECT_EQ(kTwoOne, co(kBiteDj, "deck_layer")->get());
    // A side asked for the deck the other side is on stays where it is.
    co(kBiteDj, "deck_left")->set(1.0);
    EXPECT_EQ(2.0, deck("left"));
    // The layer is derived from the sides; it cannot be set on its own.
    co(kBiteDj, "deck_layer")->set(0.0);
    EXPECT_EQ(kTwoOne, co(kBiteDj, "deck_layer")->get());
}

TEST_F(DeckLayerTest, NoDeckIsMarkedWithTwoDecks) {
    for (int deck = 1; deck <= 4; ++deck) {
        EXPECT_EQ(0.0, controlValue(kBiteDj, QStringLiteral("controller_deck%1").arg(deck)));
    }
}

TEST_F(DeckLayerTest, AnOpenDrawerOrGridPageFollowsItsSide) {
    co(kBiteDj, "four_decks")->set(1.0);
    co(kSkin, "cue_deck1")->set(1.0);
    co(kSkin, "grid_deck2")->set(1.0);
    // Only the side that moves takes its page along.
    tap("left");
    EXPECT_EQ(1.0, co(kSkin, "cue_deck3")->get());
    EXPECT_EQ(0.0, co(kSkin, "grid_deck4")->get());
    tap("left");
    EXPECT_EQ(1.0, co(kSkin, "cue_deck4")->get());
    tap("left"); // back to 1, so the right side can have 4
    co(kBiteDj, "deck_right")->set(4.0);
    EXPECT_EQ(1.0, co(kSkin, "grid_deck4")->get());
}

TEST_F(DeckLayerTest, BackToTwoDecksReturnsTheControllerAndTheSource) {
    co(kBiteDj, "four_decks")->set(1.0);
    co(kBiteDj, "deck_left")->set(4.0);
    co(kBiteDj, "deck_right")->set(1.0);
    co("[Samplers]", "source_deck_index")->set(3.0);
    co(kBiteDj, "four_decks")->set(0.0);
    EXPECT_EQ(0.0, co(kBiteDj, "four_decks")->get());
    EXPECT_EQ(1.0, deck("left"));
    EXPECT_EQ(2.0, deck("right"));
    EXPECT_EQ(0.0, co(kBiteDj, "deck_layer")->get());
    EXPECT_EQ(1.0, co("[Samplers]", "source_deck_index")->get());
}

TEST_F(DeckLayerTest, BackToTwoDecksIsRefusedWhileDeckThreeOrFourPlays) {
    co(kBiteDj, "four_decks")->set(1.0);
    co("[Channel4]", "play")->set(1.0);
    EXPECT_EQ(0.0, controlValue(kBiteDj, "two_decks_enabled"));
    co(kBiteDj, "four_decks")->set(0.0);
    EXPECT_EQ(1.0, co(kBiteDj, "four_decks")->get());

    co("[Channel4]", "play")->set(0.0);
    EXPECT_EQ(1.0, controlValue(kBiteDj, "two_decks_enabled"));
    co(kBiteDj, "four_decks")->set(0.0);
    EXPECT_EQ(0.0, co(kBiteDj, "four_decks")->get());
}

// What a mapping script sees. The engine is built after the deck_layer control
// exists, as on the device, where controllers start at the end of startup.
class DeckLayerScriptTest : public MixxxTest {
  protected:
    void SetUp() override {
        mixxx::Time::setTestMode(true);
        mixxx::Time::setTestElapsedTime(mixxx::Duration::fromMillis(10));
        m_pDeckLayer = std::make_unique<ControlObject>(DeckLayer::kDeckLayerKey);
        for (int deck = 1; deck <= 4; ++deck) {
            const QString group = QStringLiteral("[Channel%1]").arg(deck);
            for (const char* item :
                    {"co", "scratch2", "scratch2_enable", "play", "rate_ratio", "reverse"}) {
                m_controls.push_back(std::make_unique<ControlObject>(
                        ConfigKey(group, QString::fromLatin1(item))));
            }
            m_controls.push_back(std::make_unique<ControlObject>(
                    ConfigKey(group, QStringLiteral("track_loaded"))));
            m_controls.back()->set(1.0);
            m_controls.push_back(std::make_unique<ControlPotmeter>(
                    ConfigKey(group, QStringLiteral("volume")), 0.0, 1.0));
        }
        // Read by every jog release (the vinyl brake); 0 is stock behaviour.
        m_controls.push_back(std::make_unique<ControlObject>(
                ConfigKey(QStringLiteral("[BiteDJ]"), QStringLiteral("vinyl_brake"))));
        m_pResult = std::make_unique<ControlObject>(ConfigKey("[Test]", "result"));
        m_pResultGroup = std::make_unique<ControlObject>(ConfigKey("[Test]", "result_deck"));
        m_pEngine = std::make_unique<ControllerScriptEngineLegacy>(nullptr, m_logger);
        m_pEngine->initialize();
    }

    void TearDown() override {
        m_pEngine.reset();
        mixxx::Time::setTestMode(false);
    }

    bool evaluate(const QString& code) {
        return !m_pEngine->jsEngine()->evaluate(code).isError();
    }

    void setLayer(double layer) {
        m_pDeckLayer->set(layer);
        processEvents();
    }

    void processEvents() {
        application()->processEvents();
        application()->processEvents();
    }

    // The mapping moves the controller's deck-1 volume fader, |afterMs| after
    // its previous move.
    void moveFader(double parameter, int afterMs) {
        m_elapsedMs += afterMs;
        mixxx::Time::setTestElapsedTime(mixxx::Duration::fromMillis(m_elapsedMs));
        EXPECT_TRUE(evaluate(
                QStringLiteral("engine.setParameter('[Channel1]', 'volume', %1);")
                        .arg(parameter)));
    }

    qint64 m_elapsedMs = 10;

    static ControlObject* co(int deck, const QString& item) {
        return ControlObject::getControl(
                ConfigKey(QStringLiteral("[Channel%1]").arg(deck), item));
    }

    const RuntimeLoggingCategory m_logger{QByteArrayLiteral("test")};
    std::unique_ptr<ControlObject> m_pDeckLayer;
    std::vector<std::unique_ptr<ControlObject>> m_controls;
    std::unique_ptr<ControlObject> m_pResult;
    std::unique_ptr<ControlObject> m_pResultGroup;
    std::unique_ptr<ControllerScriptEngineLegacy> m_pEngine;
};

TEST_F(DeckLayerScriptTest, ValuesGoToTheDeckTheLayerSelects) {
    setLayer(kThreeFour);
    EXPECT_TRUE(evaluate("engine.setValue('[Channel1]', 'co', 0.5);"));
    EXPECT_EQ(0.0, co(1, "co")->get());
    EXPECT_EQ(0.5, co(3, "co")->get());

    co(4, "co")->set(0.25);
    EXPECT_TRUE(evaluate(
            "engine.setValue('[Test]', 'result', engine.getValue('[Channel2]', 'co'));"));
    EXPECT_EQ(0.25, m_pResult->get());

    setLayer(0.0);
    EXPECT_TRUE(evaluate("engine.setValue('[Channel1]', 'co', 0.75);"));
    EXPECT_EQ(0.75, co(1, "co")->get());
    EXPECT_EQ(0.5, co(3, "co")->get());
}

TEST_F(DeckLayerScriptTest, MovingOneSideLeavesTheOtherOnItsDeck) {
    setLayer(kOneFour);
    EXPECT_TRUE(evaluate("engine.setValue('[Channel1]', 'co', 0.5);"));
    EXPECT_TRUE(evaluate("engine.setValue('[Channel2]', 'co', 0.25);"));
    EXPECT_EQ(0.5, co(1, "co")->get());
    EXPECT_EQ(0.0, co(3, "co")->get());
    EXPECT_EQ(0.0, co(2, "co")->get());
    EXPECT_EQ(0.25, co(4, "co")->get());
}

TEST_F(DeckLayerScriptTest, AWheelOnTheOtherSideIsNotLetGoOf) {
    EXPECT_TRUE(evaluate("engine.scratchEnable(1, 128, 33+1/3, 1/8, 1/32);"));
    setLayer(kOneFour);
    EXPECT_EQ(1.0, co(1, "scratch2_enable")->get());
    EXPECT_TRUE(evaluate("engine.scratchDisable(1, false);"));
    EXPECT_EQ(0.0, co(1, "scratch2_enable")->get());
}

TEST_F(DeckLayerScriptTest, ConnectionsMoveAndKeepTheirVirtualGroup) {
    // The callback records the value it was given and which deck the group it
    // was handed names, the way a mapping picks the MIDI channel to light.
    EXPECT_TRUE(evaluate(R"(
        var conn = engine.makeConnection('[Channel1]', 'co', function(value, group) {
            engine.setValue('[Test]', 'result', value);
            engine.setValue('[Test]', 'result_deck', parseInt(group.substring(8)));
        });)"));
    co(1, "co")->set(0.1);
    co(3, "co")->set(0.3);
    processEvents();
    EXPECT_EQ(0.1, m_pResult->get());

    // The switch repaints: the callback hears deck 3's value straight away.
    m_pResult->set(0.0);
    setLayer(kThreeFour);
    EXPECT_EQ(0.3, m_pResult->get());
    EXPECT_EQ(1.0, m_pResultGroup->get());

    // And from now on follows deck 3, not deck 1.
    co(1, "co")->set(0.9);
    processEvents();
    EXPECT_EQ(0.3, m_pResult->get());
    co(3, "co")->set(0.4);
    processEvents();
    EXPECT_EQ(0.4, m_pResult->get());
    EXPECT_EQ(1.0, m_pResultGroup->get());

    // disconnect() finds it where it moved to.
    EXPECT_TRUE(evaluate("conn.disconnect();"));
    co(3, "co")->set(0.6);
    processEvents();
    EXPECT_EQ(0.4, m_pResult->get());
}

TEST_F(DeckLayerScriptTest, SoftTakeoverHoldsAFaderLeftAtTheOtherPair) {
    EXPECT_TRUE(evaluate("engine.softTakeover('[Channel1]', 'volume', true);"));

    // Deck 3 taken to 0.2 on 3+4 (the first value after enabling is always
    // dropped, the second, soon after, lands).
    setLayer(kThreeFour);
    moveFader(0.25, 10);
    moveFader(0.2, 10);
    EXPECT_DOUBLE_EQ(0.2, co(3, "volume")->get());

    // The same fader then pushed to the top for deck 1 on 1+2...
    setLayer(0.0);
    moveFader(0.5, 500);
    moveFader(1.0, 10);
    EXPECT_DOUBLE_EQ(1.0, co(1, "volume")->get());

    // ...and back on 3+4 it comes down from the top: deck 3 must not jump to
    // where the fader happens to be. Without the switch dropping each deck
    // control's takeover history, deck 3 would remember the fader as last
    // seen at 0.2 - right on its value - and take the 0.95 at once.
    setLayer(kThreeFour);
    moveFader(0.95, 500);
    moveFader(0.9, 500);
    EXPECT_DOUBLE_EQ(0.2, co(3, "volume")->get());
    EXPECT_DOUBLE_EQ(1.0, co(1, "volume")->get());
}

TEST_F(DeckLayerScriptTest, ScratchingTheWheelScratchesTheLayersDeck) {
    setLayer(kThreeFour);
    EXPECT_TRUE(evaluate("engine.scratchEnable(1, 128, 33+1/3, 1/8, 1/32);"));
    EXPECT_EQ(1.0, co(3, "scratch2_enable")->get());
    EXPECT_EQ(0.0, co(1, "scratch2_enable")->get());
    EXPECT_TRUE(evaluate(
            "engine.setValue('[Test]', 'result', engine.isScratching(1) ? 1 : 0);"));
    EXPECT_EQ(1.0, m_pResult->get());
    EXPECT_TRUE(evaluate("engine.scratchDisable(1, false);"));
    EXPECT_EQ(0.0, co(3, "scratch2_enable")->get());
}

TEST_F(DeckLayerScriptTest, AWheelHeldAcrossTheSwitchLetsGoOfItsOldDeck) {
    EXPECT_TRUE(evaluate("engine.scratchEnable(1, 128, 33+1/3, 1/8, 1/32);"));
    EXPECT_EQ(1.0, co(1, "scratch2_enable")->get());
    setLayer(kThreeFour);
    // Released the way a lift-off is: the ramp runs out on the scratch timer.
    for (int i = 0; i < 2000 && co(1, "scratch2_enable")->get() != 0.0; ++i) {
        QThread::msleep(1);
        processEvents();
    }
    EXPECT_EQ(0.0, co(1, "scratch2_enable")->get());
    EXPECT_EQ(0.0, co(3, "scratch2_enable")->get());
}

#include "mixer/decklayer.h"

#include "control/controlobject.h"
#include "control/controlproxy.h"
#include "control/controlpushbutton.h"
#include "mixer/playermanager.h"
#include "moc_decklayer.cpp"
#include "notifications/notifications.h"

namespace {

const QString kBiteDj = QStringLiteral("[BiteDJ]");
const QString kSkin = QStringLiteral("[Skin]");

constexpr int kNumDecks = 4;
// The decks a two-deck controller addresses: one per side.
constexpr int kSides = 2;

const QString kChannelPrefix = QStringLiteral("[Channel");
const QString kChannel1 = QStringLiteral("[Channel1]");
const QString kChannel2 = QStringLiteral("[Channel2]");

QString channelGroup(int deck) {
    return QStringLiteral("[Channel%1]").arg(deck);
}

// WidgetStack page triggers the skin keeps one of per deck, all of which show
// one deck's page in place of the other side's. On a switch an open one moves
// to the deck its side now drives. The deck number is appended.
const QStringList kPerDeckTriggers = {
        QStringLiteral("cue_deck"),
        QStringLiteral("loop_deck"),
        QStringLiteral("jump_deck"),
        QStringLiteral("grid_deck"),
};

const ConfigKey kSourceDeckKey(
        QStringLiteral("[Samplers]"), QStringLiteral("source_deck_index"));

} // namespace

const ConfigKey DeckLayer::kFourDecksKey(kBiteDj, QStringLiteral("four_decks"));
const ConfigKey DeckLayer::kDeckLayerKey(kBiteDj, QStringLiteral("deck_layer"));
const ConfigKey DeckLayer::kDeckLeftKey(kBiteDj, QStringLiteral("deck_left"));
const ConfigKey DeckLayer::kDeckRightKey(kBiteDj, QStringLiteral("deck_right"));
const ConfigKey DeckLayer::kDeckLeftNextKey(kBiteDj, QStringLiteral("deck_left_next"));
const ConfigKey DeckLayer::kDeckRightNextKey(kBiteDj, QStringLiteral("deck_right_next"));

QAtomicPointer<DeckLayer> DeckLayer::s_pInstance;

// static
QString DeckLayer::remapGroup(const QString& group, int layer) {
    if (layer == 0 || !group.contains(kChannelPrefix)) {
        return group;
    }
    const QString left = channelGroup(leftDeck(layer));
    const QString right = channelGroup(rightDeck(layer));
    // Both at once rather than one after the other, so swapped sides (left on
    // 2, right on 1) cannot have the first replacement replaced again.
    // Runs on every MIDI message while a side is moved (a jog wheel is ~1,000
    // a second), hence views rather than mid() copies.
    const QStringView view(group);
    QString result;
    result.reserve(group.size());
    qsizetype pos = 0;
    while (pos < view.size()) {
        const QStringView rest = view.mid(pos);
        if (rest.startsWith(kChannel1)) {
            result += left;
            pos += kChannel1.size();
        } else if (rest.startsWith(kChannel2)) {
            result += right;
            pos += kChannel2.size();
        } else {
            result += group.at(pos);
            ++pos;
        }
    }
    return result;
}

// static
ConfigKey DeckLayer::remapKey(const ConfigKey& key, int layer) {
    if (layer == 0) {
        return key;
    }
    return ConfigKey(remapGroup(key.group, layer), remapGroup(key.item, layer));
}

// static
int DeckLayer::remapDeck(int deck, int layer) {
    if (deck == 1) {
        return leftDeck(layer);
    }
    if (deck == 2) {
        return rightDeck(layer);
    }
    return deck;
}

// static
bool DeckLayer::namesDecks(const ConfigKey& key, int decks) {
    for (int deck = 1; deck <= kNumDecks; ++deck) {
        if (!(decks & (1 << (deck - 1)))) {
            continue;
        }
        const QString channel = channelGroup(deck);
        if (key.group.contains(channel) || key.item.contains(channel)) {
            return true;
        }
    }
    return false;
}

// static
int DeckLayer::decksChangedBy(int from, int to) {
    int decks = 0;
    for (int side = 1; side <= kSides; ++side) {
        const int fromDeck = remapDeck(side, from);
        const int toDeck = remapDeck(side, to);
        if (fromDeck != toDeck) {
            decks |= (1 << (fromDeck - 1)) | (1 << (toDeck - 1));
        }
    }
    return decks;
}

DeckLayer::DeckLayer(UserSettingsPointer pConfig)
        : m_pConfig(pConfig),
          m_pNumDecks(nullptr),
          m_sideDeck{1, 2} {
    m_pCoFourDecks = std::make_unique<ControlPushButton>(kFourDecksKey);
    m_pCoFourDecks->setButtonMode(ControlPushButton::TOGGLE);
    m_pCoFourDecks->set(m_pConfig->getValue(kFourDecksKey, 0) != 0 ? 1.0 : 0.0);
    m_pCoFourDecks->connectValueChangeRequest(this, &DeckLayer::onFourDecksChangeRequest);

    // Not persisted: a unit always comes up on decks 1 and 2, which is where a
    // DJ who never turned four decks on expects the controller to be.
    m_pCoDeckLayer = std::make_unique<ControlObject>(kDeckLayerKey);
    m_pCoDeckLayer->setReadOnly();
    const std::array<ConfigKey, kSides> sideKeys = {kDeckLeftKey, kDeckRightKey};
    const std::array<ConfigKey, kSides> nextKeys = {kDeckLeftNextKey, kDeckRightNextKey};
    for (int side = 1; side <= kSides; ++side) {
        auto& pDeck = m_pCoSideDeck[side - 1];
        pDeck = std::make_unique<ControlObject>(sideKeys[side - 1]);
        pDeck->set(side);
        pDeck->connectValueChangeRequest(this, [this, side](double value) {
            onSideChangeRequest(side, value);
        });
        auto& pNext = m_pCoSideNext[side - 1];
        pNext = std::make_unique<ControlPushButton>(nextKeys[side - 1]);
        // A change request rather than valueChanged: that one is not emitted
        // for a set() on the control itself, and a tap must land whoever
        // writes it (the skin, a mapping, a test).
        pNext->connectValueChangeRequest(this, [this, side](double value) {
            m_pCoSideNext[side - 1]->setAndConfirm(value);
            onSideNext(side, value);
        });
    }

    for (int i = 0; i < kNumDecks; ++i) {
        m_pCoControllerDeck[i] = std::make_unique<ControlObject>(
                ConfigKey(kBiteDj, QStringLiteral("controller_deck%1").arg(i + 1)));
        m_pCoControllerDeck[i]->setReadOnly();
    }
    m_pCoTwoDecksEnabled = std::make_unique<ControlObject>(
            ConfigKey(kBiteDj, QStringLiteral("two_decks_enabled")));
    m_pCoTwoDecksEnabled->setReadOnly();

    // Decks 3 and 4 are added when the skin's num_decks attribute is applied,
    // i.e. after this is built, so their play controls are picked up as they
    // appear.
    m_pNumDecks = new ControlProxy(QStringLiteral("[App]"),
            QStringLiteral("num_decks"),
            this,
            ControlFlag::NoAssertIfMissing);
    m_pNumDecks->connectValueChanged(this, [this](double) { watchNewDecks(); });
    watchNewDecks();

    updateDerived();
    s_pInstance.storeRelease(this);
}

DeckLayer::~DeckLayer() {
    s_pInstance.storeRelease(nullptr);
}

void DeckLayer::watchNewDecks() {
    for (int deck = kSides + static_cast<int>(m_playProxies.size()); deck < kNumDecks; ++deck) {
        const ConfigKey playKey(PlayerManager::groupForDeck(deck), QStringLiteral("play"));
        if (!ControlObject::exists(playKey)) {
            // Not created yet; retried on the next num_decks change.
            break;
        }
        // Play changes on the engine thread; the proxy queues it onto ours.
        auto* pPlay = new ControlProxy(playKey, this);
        pPlay->connectValueChanged(this, [this](double) { updateDerived(); });
        m_playProxies.append(pPlay);
    }
    updateDerived();
}

bool DeckLayer::decksThreeAndFourPlaying() const {
    for (const ControlProxy* pPlay : m_playProxies) {
        if (pPlay->toBool()) {
            return true;
        }
    }
    return false;
}

int DeckLayer::numDecksShown() const {
    return m_pCoFourDecks->get() != 0.0 ? kNumDecks : kSides;
}

bool DeckLayer::isFreeFor(int side, int deck) const {
    // Decks 3 and 4 only while they are on screen: the controller must not be
    // able to play something nobody can see. Never the other side's deck: two
    // sides on one deck would leave a deck on screen that nothing drives.
    return deck >= 1 && deck <= numDecksShown() && deck != m_sideDeck[kSides - side];
}

void DeckLayer::onFourDecksChangeRequest(double value) {
    const double fourDecks = value != 0.0 ? 1.0 : 0.0;
    if (fourDecks == m_pCoFourDecks->get()) {
        return;
    }
    if (fourDecks == 0.0 && decksThreeAndFourPlaying()) {
        // Decided on the live state rather than on two_decks_enabled, so a
        // request that was queued before a deck started cannot slip through.
        if (auto* pNotifications = Notifications::tryInstance()) {
            pNotifications->publish(
                    tr("Stop decks 3 and 4 before switching back to two decks"),
                    Notifications::Severity::Warning);
        }
        return;
    }
    m_pCoFourDecks->setAndConfirm(fourDecks);
    onFourDecksChanged(fourDecks);
}

void DeckLayer::onFourDecksChanged(double value) {
    m_pConfig->setValue(kFourDecksKey, static_cast<int>(value));
    if (value == 0.0) {
        // Back to two decks: the controller returns to 1 | 2, and nothing on
        // screen may go on pointing at a deck that is no longer shown.
        setSides(1, 2);
        if (ControlObject* pSource = ControlObject::getControl(
                    kSourceDeckKey, ControlFlag::AllowMissingOrInvalid)) {
            const int source = static_cast<int>(pSource->get());
            if (source >= kSides && source < kNumDecks) {
                pSource->set(source - kSides);
            }
        }
    }
    updateDerived();
}

void DeckLayer::onSideChangeRequest(int side, double value) {
    const int deck = static_cast<int>(value);
    if (deck != value || deck == m_sideDeck[side - 1] || !isFreeFor(side, deck)) {
        return;
    }
    if (side == 1) {
        setSides(deck, m_sideDeck[1]);
    } else {
        setSides(m_sideDeck[0], deck);
    }
}

void DeckLayer::onSideNext(int side, double value) {
    if (value <= 0.0) {
        // The release of the push.
        return;
    }
    const int current = m_sideDeck[side - 1];
    for (int step = 1; step < kNumDecks; ++step) {
        const int deck = (current - 1 + step) % kNumDecks + 1;
        if (isFreeFor(side, deck)) {
            onSideChangeRequest(side, deck);
            return;
        }
    }
    // Nowhere free to go (two decks): the side stays where it is.
}

void DeckLayer::setSides(int left, int right) {
    const std::array<int, kSides> from = m_sideDeck;
    if (from[0] == left && from[1] == right) {
        return;
    }
    m_sideDeck = {left, right};
    for (int side = 1; side <= kSides; ++side) {
        m_pCoSideDeck[side - 1]->setAndConfirm(m_sideDeck[side - 1]);
    }
    // The skin's pages first, then the controllers, which hear the layer.
    for (int side = 1; side <= kSides; ++side) {
        movePages(from[side - 1], m_sideDeck[side - 1]);
    }
    m_pCoDeckLayer->forceSet(encodeLayer(left, right));
    updateDerived();
}

void DeckLayer::movePages(int fromDeck, int toDeck) {
    if (fromDeck == toDeck) {
        return;
    }
    for (const QString& trigger : kPerDeckTriggers) {
        ControlObject* pFrom = ControlObject::getControl(
                ConfigKey(kSkin, trigger + QString::number(fromDeck)),
                ControlFlag::AllowMissingOrInvalid);
        if (!pFrom || pFrom->get() <= 0.0) {
            continue;
        }
        if (ControlObject* pTo = ControlObject::getControl(
                    ConfigKey(kSkin, trigger + QString::number(toDeck)),
                    ControlFlag::AllowMissingOrInvalid)) {
            pTo->set(1.0);
        }
    }
}

void DeckLayer::updateDerived() {
    const bool fourDecks = m_pCoFourDecks->get() != 0.0;
    for (int i = 0; i < kNumDecks; ++i) {
        const int deck = i + 1;
        const bool onController = fourDecks &&
                (deck == m_sideDeck[0] || deck == m_sideDeck[1]);
        m_pCoControllerDeck[i]->forceSet(onController ? 1.0 : 0.0);
    }
    m_pCoTwoDecksEnabled->forceSet(decksThreeAndFourPlaying() ? 0.0 : 1.0);
}

#pragma once

#include <QAtomicPointer>
#include <QList>
#include <QObject>
#include <QString>
#include <array>
#include <memory>

#include "preferences/usersettings.h"

class ConfigKey;
class ControlObject;
class ControlProxy;
class ControlPushButton;

/// Bite DJ: four decks on a two-deck controller.
///
/// The DDJ-400 / FLX4 have two jog wheels and two sets of pads, so the unit
/// shows two decks. Settings -> General -> Decks: 2 | 4 ([BiteDJ],four_decks,
/// persisted, default 2) adds decks 3 and 4 to the skin, and either side of
/// the controller can then be put on any of the four decks from the ends of
/// the top bar: the button left of PLAY reads the deck the controller's left
/// side drives ([BiteDJ],deck_left, 1-4), the one right of SETTINGS the right
/// side's ([BiteDJ],deck_right). A tap ([BiteDJ],deck_left_next /
/// deck_right_next) moves that side on to the next deck, in order and
/// wrapping, that the other side is not on, so each side always has exactly
/// one deck and the two are never on the same one. Neither is persisted, so
/// every launch starts on 1 | 2. With two decks that is all there is, and a
/// tap changes nothing.
///
/// [BiteDJ],deck_layer (read-only) is the pair encoded as one value, 0 for
/// 1 | 2, so a missing control (tests, stock) means 1 | 2. That is what the
/// controller layer follows and what remapKey() / remapDeck() take;
/// encodeLayer() / leftDeck() / rightDeck() convert.
///
/// The switch lives in the controller layer, not in any one mapping, so it
/// works for every mapping unchanged: a mapping keeps addressing *virtual*
/// decks [Channel1] (left) and [Channel2] (right), and MidiController (XML
/// bindings and output LEDs) and ControllerScriptInterfaceLegacy
/// (engine.getValue / setValue / makeConnection / softTakeover / scratch*)
/// translate them to the physical deck through remapKey() / remapDeck().
/// Callbacks still receive the virtual group, so a script that derives a MIDI
/// channel from it keeps lighting the side of the controller it always lit.
/// See those two classes for what happens to LEDs, soft takeover and a wheel
/// held down across a switch.
///
/// The remap is a textual one on "[Channel1]" / "[Channel2]" anywhere in the
/// group *or* the item, because the deck is also named inside other groups'
/// keys: [QuickEffectRack1_[Channel1]] (the filter knob),
/// [EqualizerRack1_[Channel1]_Effect1] (the EQs), and
/// [EffectRack1_EffectUnit1],group_[Channel1]_enable (Beat FX channel select).
/// Both are replaced in one pass, so the sides can swap (left on 2, right on
/// 1). [Channel3] / [Channel4] are never remapped, so a mapping that names
/// decks 3 and 4 itself keeps them.
///
/// The skin follows the sides too: the deck strips under every page, the cue
/// drawer, and the FX panel's KEY and GRID pages show the two decks the
/// controller drives, the left side's on the left. Those switch on deck_left /
/// deck_right directly; the drawer and GRID are WidgetStacks, so on a switch
/// this class moves an open drawer or GRID page from the deck a side left to
/// the one it now drives (cue_deck1 -> cue_deck3, ...).
///
/// Switching back to two decks puts the sides back on 1 | 2, and is refused
/// while deck 3 or 4 is playing - they would keep playing with nothing on
/// screen or on the controller left to stop them.
/// [BiteDJ],two_decks_enabled (read-only) greys the 2 segment out for it.
class DeckLayer : public QObject {
    Q_OBJECT
  public:
    explicit DeckLayer(UserSettingsPointer pConfig);
    ~DeckLayer() override;

    static DeckLayer* tryInstance() {
        return s_pInstance.loadAcquire();
    }

    static const ConfigKey kFourDecksKey;
    /// The encoded pair, read-only: what the controllers follow.
    static const ConfigKey kDeckLayerKey;
    /// The deck (1-4) each side drives. A set naming a deck that is not on
    /// screen or that the other side is on is refused.
    static const ConfigKey kDeckLeftKey;
    static const ConfigKey kDeckRightKey;
    /// Push: moves that side on to the next free deck (the top bar's taps).
    static const ConfigKey kDeckLeftNextKey;
    static const ConfigKey kDeckRightNextKey;

    /// The layer value for the left side on |leftDeck| and the right side on
    /// |rightDeck| (1-based); 0 for 1 | 2.
    static constexpr int encodeLayer(int leftDeck, int rightDeck) {
        return ((leftDeck - 1) & 3) | ((((rightDeck - 1) ^ 1) & 3) << 2);
    }
    static constexpr int leftDeck(int layer) {
        return (layer & 3) + 1;
    }
    static constexpr int rightDeck(int layer) {
        return (((layer >> 2) & 3) ^ 1) + 1;
    }

    /// The physical group/key/deck a controller addressing |group| means while
    /// |layer| is selected. 0 is the identity. Pure; safe on any thread.
    static QString remapGroup(const QString& group, int layer);
    static ConfigKey remapKey(const ConfigKey& key, int layer);
    /// 1-based deck numbers, as engine.scratchEnable() and friends take them.
    static int remapDeck(int deck, int layer);
    /// Whether |key| names one of |decks| (bit N-1 for deck N) anywhere in it.
    static bool namesDecks(const ConfigKey& key, int decks);
    /// The decks (bit N-1 for deck N) a switch from |from| to |to| moves a
    /// side off or onto: the ones whose controls the controller's knobs and
    /// faders stop or start driving.
    static int decksChangedBy(int from, int to);

  private:
    void onFourDecksChangeRequest(double value);
    void onSideChangeRequest(int side, double value);
    void onSideNext(int side, double value);
    void onFourDecksChanged(double value);
    int numDecksShown() const;
    bool isFreeFor(int side, int deck) const;
    void setSides(int left, int right);
    void movePages(int fromDeck, int toDeck);
    void updateDerived();
    // Picks up decks 3 and 4 once they exist.
    void watchNewDecks();
    bool decksThreeAndFourPlaying() const;

    static QAtomicPointer<DeckLayer> s_pInstance;

    UserSettingsPointer m_pConfig;
    std::unique_ptr<ControlPushButton> m_pCoFourDecks;
    // Read-only: the encoded pair, kept in step with the two sides.
    std::unique_ptr<ControlObject> m_pCoDeckLayer;
    // [BiteDJ],deck_left / deck_right and their _next pushes.
    std::array<std::unique_ptr<ControlObject>, 2> m_pCoSideDeck;
    std::array<std::unique_ptr<ControlPushButton>, 2> m_pCoSideNext;
    // 1 while that deck is one of the two the controller drives (only ever
    // set with four decks on, where there is something to tell apart).
    std::array<std::unique_ptr<ControlObject>, 4> m_pCoControllerDeck;
    std::unique_ptr<ControlObject> m_pCoTwoDecksEnabled;
    ControlProxy* m_pNumDecks;
    // [Channel3],play and [Channel4],play, as far as they exist yet.
    QList<ControlProxy*> m_playProxies;
    // The deck (1-4) each side drives: [0] left, [1] right.
    std::array<int, 2> m_sideDeck;
};

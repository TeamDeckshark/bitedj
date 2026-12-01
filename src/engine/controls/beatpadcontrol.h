#pragma once

#include <QList>
#include <QObject>
#include <QString>
#include <memory>

#include "preferences/configobject.h"
#include "preferences/usersettings.h"

class ControlObject;
class ControlPushButton;

/// Pad slots: the eight performance pads of a deck as logical controls.
///
/// A controller's pads used to name a fixed engine control each
/// (`beatloop_4_toggle`) or a size baked into its script. A pad slot splits
/// that in two:
///
///  * the *gesture* a physical input makes stays the mapping's choice: which
///    pad, which mode, roll vs. toggle. Mappings address `beatloop_padN_*` and
///    `beatjump_padN_activate`, so the slot is the stable thing an input binds
///    to, whoever made the binding (an XML mapping today, a binding learned on
///    screen later);
///  * the *amount* is a per-deck, per-pad parameter (`beatloop_padN_size`,
///    `beatjump_padN_size`) the DJ sets on screen, saved to mixxx.cfg the
///    moment it changes.
///
/// So the slot and the amount are both ordinary controls: anything that can
/// write a control can trigger a pad or retune one.
namespace mixxx::beatpad {

inline constexpr int kPadCount = 8;

enum class Kind {
    Loop,
    Jump,
};

/// The amounts the on-screen arrows step through, smallest first.
const QList<double>& stepLadder();

/// The next ladder value above (direction > 0) or below (direction < 0) the
/// magnitude of `size`, keeping its sign. A size off the ladder (a mapping's
/// 32, or a controller's x16 bank) steps to the nearest ladder value in that
/// direction. Returns `size` unchanged when there is nowhere left to go.
double steppedSize(double size, int direction);

/// What the pads hold before the DJ changes them: the amounts the stock
/// DDJ-400 / FLX2 / FLX4 mappings had hard-coded. Jumps alternate back and
/// forward, so the sign is the direction. `pad` is 1-based.
double defaultSize(Kind kind, int pad);

/// Whether a size is one a pad of that kind can hold.
bool isValidSize(Kind kind, double size);

/// Whether a group gets pad slots. Decks only: a sampler or the preview deck
/// has no pads, and nothing for the DJ to tune.
bool hasPads(const QString& group);

/// "beatloop" / "beatjump".
QString controlPrefix(Kind kind);

/// Where a pad's amount is saved in mixxx.cfg.
ConfigKey configKey(const QString& group, Kind kind, int pad);

/// A pad amount the way a pad shows it: "1/16", "1/3", "4", "32". Jumps are
/// shown by magnitude; the direction is the pad's own.
QString formatSize(double size);

} // namespace mixxx::beatpad

/// The amount one pad acts on: `<prefix>_padN_size`, with `_size_up` /
/// `_size_down` steppers. Seeded from mixxx.cfg (or the default) and written
/// back on every change, since the unit is switched off at the wall.
class BeatPadSizeControl : public QObject {
    Q_OBJECT
  public:
    BeatPadSizeControl(const QString& group,
            mixxx::beatpad::Kind kind,
            int pad,
            UserSettingsPointer pConfig);
    ~BeatPadSizeControl() override;

    double size() const;
    void resetToDefault();

  signals:
    void sizeChanged(double size);

  private:
    void slotSizeChangeRequest(double size);
    void slotUp(double pressed);
    void slotDown(double pressed);
    void apply(double size, bool persist);

    const QString m_group;
    const mixxx::beatpad::Kind m_kind;
    const int m_pad;
    UserSettingsPointer m_pConfig;
    std::unique_ptr<ControlObject> m_pSize;
    std::unique_ptr<ControlPushButton> m_pUp;
    std::unique_ptr<ControlPushButton> m_pDown;
};

/// A jump pad: `beatjump_padN_activate` jumps by the pad's signed size.
class BeatJumpPadControl : public QObject {
    Q_OBJECT
  public:
    BeatJumpPadControl(const QString& group, int pad, UserSettingsPointer pConfig);
    ~BeatJumpPadControl() override;

    BeatPadSizeControl* sizeControl() const {
        return m_pSize.get();
    }

  signals:
    void beatJump(double beats);

  private:
    void slotActivate(double pressed);

    std::unique_ptr<BeatPadSizeControl> m_pSize;
    std::unique_ptr<ControlPushButton> m_pActivate;
};

#pragma once

#include <QAtomicPointer>
#include <QObject>
#include <memory>

#include "preferences/usersettings.h"

class ControlPushButton;

/// Bite DJ: orientation of the Play page's scrolling waveforms.
///
/// Horizontal (the default) is one row per deck, stacked top to bottom, time
/// running left to right. Vertical is one column per deck, side by side, time
/// running top to bottom — the layout a DJ coming from a vertical-waveform
/// controller screen expects.
///
/// Owns `[BiteDJ],vertical_waveforms` (0/1, persisted), a two-state TOGGLE so
/// a single cycle button can flip it (General -> Wave). Orientation is fixed
/// when a waveform renderer is set up (`<Orientation>` on `<Visual>`), and the
/// two layouts are different widget trees, so a change is a skin reload rather
/// than a repaint — see `verticalChanged`. The skin parser asks `isVertical()`
/// whenever a `<Template>` carries a `vertical_waveforms_src` attribute and
/// instantiates that template instead of `src`. Stock Mixxx ignores the
/// attribute, so the skin still parses there, horizontally.
class WaveformOrientation : public QObject {
    Q_OBJECT
  public:
    explicit WaveformOrientation(UserSettingsPointer pConfig);
    ~WaveformOrientation() override;

    /// Null when not constructed (stock Mixxx, test harnesses).
    static WaveformOrientation* tryInstance();

    /// False when there is no instance.
    static bool isVertical();

  signals:
    /// Emitted after the new value is persisted. MixxxMainWindow reboots the
    /// skin view on this.
    void verticalChanged(bool vertical);

  private slots:
    void onVerticalChanged(double value);

  private:
    static QAtomicPointer<WaveformOrientation> s_pInstance;

    UserSettingsPointer m_pConfig;
    std::unique_ptr<ControlPushButton> m_pCoVertical;
    bool m_vertical;
};

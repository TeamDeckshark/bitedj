#include "engine/controls/beatpadcontrol.h"

#include <QRegularExpression>
#include <cmath>

#include "control/controlobject.h"
#include "control/controlpushbutton.h"
#include "moc_beatpadcontrol.cpp"

namespace mixxx::beatpad {

namespace {

// Same span the engine's beatloop_size / beatjump_size accept.
constexpr double kMinSize = 1.0 / 32;
constexpr double kMaxSize = 512;

// Relative tolerance for "is this the same amount": 1/3 survives a round trip
// through mixxx.cfg only to ~15 digits.
constexpr double kSameSizeTolerance = 1e-6;

bool sameMagnitude(double a, double b) {
    return std::fabs(a - b) <= kSameSizeTolerance * std::max(a, b);
}

const QString kConfigGroup = QStringLiteral("[BiteDJ]");

} // namespace

const QList<double>& stepLadder() {
    static const QList<double> kLadder = {
            1.0 / 16,
            1.0 / 8,
            1.0 / 4,
            1.0 / 3,
            1.0 / 2,
            1,
            2,
            3,
            4,
            8,
            16,
            32,
    };
    return kLadder;
}

double steppedSize(double size, int direction) {
    if (direction == 0 || size == 0 || !std::isfinite(size)) {
        return size;
    }
    const double sign = size < 0 ? -1.0 : 1.0;
    const double magnitude = std::fabs(size);
    const QList<double>& ladder = stepLadder();
    if (direction > 0) {
        for (double step : ladder) {
            if (step > magnitude && !sameMagnitude(step, magnitude)) {
                return sign * step;
            }
        }
    } else {
        for (auto it = ladder.crbegin(); it != ladder.crend(); ++it) {
            if (*it < magnitude && !sameMagnitude(*it, magnitude)) {
                return sign * *it;
            }
        }
    }
    return size;
}

double defaultSize(Kind kind, int pad) {
    if (pad < 1 || pad > kPadCount) {
        return kind == Kind::Loop ? 4 : 1;
    }
    switch (kind) {
    case Kind::Loop: {
        // 1/4, 1/2, 1, 2 (the roll pads) then 4, 8, 16, 32.
        return std::ldexp(1.0, pad - 3);
    }
    case Kind::Jump: {
        // -1, +1, -2, +2, -4, +4, -8, +8.
        const double magnitude = std::ldexp(1.0, (pad - 1) / 2);
        return pad % 2 == 1 ? -magnitude : magnitude;
    }
    }
    return 1;
}

bool isValidSize(Kind kind, double size) {
    if (!std::isfinite(size)) {
        return false;
    }
    const double magnitude = std::fabs(size);
    if (kind == Kind::Loop && size <= 0) {
        // The engine does not do negative beatloops.
        return false;
    }
    return magnitude >= kMinSize && magnitude <= kMaxSize;
}

bool hasPads(const QString& group) {
    static const QRegularExpression kDeckGroup(QStringLiteral("^\\[Channel\\d+\\]$"));
    return kDeckGroup.match(group).hasMatch();
}

QString controlPrefix(Kind kind) {
    return kind == Kind::Loop ? QStringLiteral("beatloop") : QStringLiteral("beatjump");
}

ConfigKey configKey(const QString& group, Kind kind, int pad) {
    QString deck = group;
    deck.remove(QChar('[')).remove(QChar(']'));
    return ConfigKey(kConfigGroup,
            QStringLiteral("pad_%1_%2_%3").arg(deck, controlPrefix(kind), QString::number(pad)));
}

QString formatSize(double size) {
    const double magnitude = std::fabs(size);
    if (magnitude <= 0 || !std::isfinite(magnitude)) {
        return QString();
    }
    if (magnitude < 1) {
        const double denominator = 1 / magnitude;
        const double rounded = std::round(denominator);
        if (sameMagnitude(rounded, denominator)) {
            return QStringLiteral("1/%1").arg(static_cast<int>(rounded));
        }
    }
    const double rounded = std::round(magnitude);
    if (sameMagnitude(rounded, magnitude)) {
        return QString::number(static_cast<int>(rounded));
    }
    return QString::number(magnitude, 'g', 3);
}

} // namespace mixxx::beatpad

using namespace mixxx;

BeatPadSizeControl::BeatPadSizeControl(const QString& group,
        beatpad::Kind kind,
        int pad,
        UserSettingsPointer pConfig)
        : m_group(group),
          m_kind(kind),
          m_pad(pad),
          m_pConfig(pConfig) {
    const QString prefix = QStringLiteral("%1_pad%2_size")
                                   .arg(beatpad::controlPrefix(kind), QString::number(pad));
    const double defaultSize = beatpad::defaultSize(kind, pad);
    m_pSize = std::make_unique<ControlObject>(
            ConfigKey(group, prefix), true, false, false, defaultSize);
    m_pSize->connectValueChangeRequest(
            this, &BeatPadSizeControl::slotSizeChangeRequest, Qt::DirectConnection);

    m_pUp = std::make_unique<ControlPushButton>(ConfigKey(group, prefix + QStringLiteral("_up")));
    m_pUp->setKbdRepeatable(true);
    connect(m_pUp.get(),
            &ControlObject::valueChanged,
            this,
            &BeatPadSizeControl::slotUp,
            Qt::DirectConnection);
    m_pDown = std::make_unique<ControlPushButton>(
            ConfigKey(group, prefix + QStringLiteral("_down")));
    m_pDown->setKbdRepeatable(true);
    connect(m_pDown.get(),
            &ControlObject::valueChanged,
            this,
            &BeatPadSizeControl::slotDown,
            Qt::DirectConnection);

    double size = defaultSize;
    if (m_pConfig) {
        bool ok = false;
        const double stored = m_pConfig->getValueString(
                                               beatpad::configKey(group, kind, pad))
                                      .toDouble(&ok);
        if (ok && beatpad::isValidSize(kind, stored)) {
            size = stored;
        }
    }
    apply(size, false);
}

BeatPadSizeControl::~BeatPadSizeControl() = default;

double BeatPadSizeControl::size() const {
    return m_pSize->get();
}

void BeatPadSizeControl::resetToDefault() {
    apply(beatpad::defaultSize(m_kind, m_pad), false);
    if (m_pConfig) {
        m_pConfig->remove(beatpad::configKey(m_group, m_kind, m_pad));
    }
}

void BeatPadSizeControl::slotSizeChangeRequest(double size) {
    if (!beatpad::isValidSize(m_kind, size)) {
        return;
    }
    apply(size, true);
}

void BeatPadSizeControl::slotUp(double pressed) {
    if (pressed > 0) {
        apply(beatpad::steppedSize(size(), 1), true);
    }
}

void BeatPadSizeControl::slotDown(double pressed) {
    if (pressed > 0) {
        apply(beatpad::steppedSize(size(), -1), true);
    }
}

void BeatPadSizeControl::apply(double size, bool persist) {
    const bool changed = size != m_pSize->get();
    m_pSize->setAndConfirm(size);
    if (persist && changed && m_pConfig) {
        // Full precision, so 1/3 reads back as the ladder's own 1/3.
        m_pConfig->setValue(beatpad::configKey(m_group, m_kind, m_pad),
                QString::number(size, 'g', 17));
    }
    if (changed) {
        emit sizeChanged(size);
    }
}

BeatJumpPadControl::BeatJumpPadControl(
        const QString& group, int pad, UserSettingsPointer pConfig)
        : m_pSize(std::make_unique<BeatPadSizeControl>(
                  group, beatpad::Kind::Jump, pad, pConfig)) {
    m_pActivate = std::make_unique<ControlPushButton>(
            ConfigKey(group, QStringLiteral("beatjump_pad%1_activate").arg(pad)));
    connect(m_pActivate.get(),
            &ControlObject::valueChanged,
            this,
            &BeatJumpPadControl::slotActivate,
            Qt::DirectConnection);
}

BeatJumpPadControl::~BeatJumpPadControl() = default;

void BeatJumpPadControl::slotActivate(double pressed) {
    if (pressed > 0) {
        emit beatJump(m_pSize->size());
    }
}

#include "skin/waveformorientation.h"

#include "control/controlpushbutton.h"
#include "moc_waveformorientation.cpp"

namespace {

const QString kGroup = QStringLiteral("[BiteDJ]");
const QString kItem = QStringLiteral("vertical_waveforms");
constexpr double kDefault = 0.0;

} // namespace

QAtomicPointer<WaveformOrientation> WaveformOrientation::s_pInstance = nullptr;

WaveformOrientation::WaveformOrientation(UserSettingsPointer pConfig)
        : m_pConfig(pConfig),
          m_vertical(false) {
    // Constructed by CoreServices before the skin parses, since the parser
    // consults it while it builds the Play page. Seeded from the persisted
    // value and written back on change, same pattern as HighContrast.
    const ConfigKey key(kGroup, kItem);
    m_vertical = m_pConfig->getValue(key, kDefault) != 0.0;
    m_pCoVertical = std::make_unique<ControlPushButton>(key);
    m_pCoVertical->setButtonMode(ControlPushButton::TOGGLE);
    m_pCoVertical->setStates(2);
    m_pCoVertical->set(m_vertical ? 1.0 : 0.0);
    connect(m_pCoVertical.get(),
            &ControlObject::valueChanged,
            this,
            &WaveformOrientation::onVerticalChanged);

    s_pInstance.storeRelease(this);
}

WaveformOrientation::~WaveformOrientation() {
    s_pInstance.storeRelease(nullptr);
}

// static
WaveformOrientation* WaveformOrientation::tryInstance() {
    return s_pInstance.loadAcquire();
}

// static
bool WaveformOrientation::isVertical() {
    WaveformOrientation* pInstance = tryInstance();
    return pInstance && pInstance->m_vertical;
}

void WaveformOrientation::onVerticalChanged(double value) {
    const bool vertical = value != 0.0;
    if (vertical == m_vertical) {
        return;
    }
    m_vertical = vertical;
    // Flushed immediately: the unit is powered off at the wall and never
    // runs the exit-time save.
    m_pConfig->setValue(ConfigKey(kGroup, kItem), m_vertical ? 1.0 : 0.0);
    m_pConfig->save();
    emit verticalChanged(m_vertical);
}

// The Levels page's master Graphic EQ is for the room, not the take: a
// recording is always made at 0 dB on every band, whatever the EQ is set to and
// in either EQ or Iso mode. The EQ lives on [MasterOutput], which EngineMixer
// processes after it has handed the record/broadcast (sidechain) buffer over.
// These tests pin that ordering with the real engine and effects chain, and
// that no EQ setting can put NaN on the main output.
#include <gtest/gtest.h>

#include <cmath>
#include <memory>

#include "control/controlindicatortimer.h"
#include "control/controlobject.h"
#include "control/controlproxy.h"
#include "effects/effectsmanager.h"
#include "engine/channelhandle.h"
#include "engine/channels/enginechannel.h"
#include "engine/enginemixer.h"
#include "test/mixxxtest.h"
#include "util/defs.h"
#include "util/sample.h"

namespace {

const QString kMainGroup = QStringLiteral("[Master]");
const QString kOutputEqGroup = QStringLiteral("[OutputEffectRack_[Master]_Effect1]");
const QString kSourceGroup = QStringLiteral("[Auxiliary1]");
constexpr int kBufferSize = 1024; // samples, i.e. 512 stereo frames
constexpr int kNumBands = 8;

// A continuous two-tone signal (bass + presence) so a boost or cut on any part
// of the EQ visibly changes the main output.
class ToneChannel : public EngineChannel {
  public:
    ToneChannel(EngineMixer* pEngineMixer)
            : EngineChannel(pEngineMixer->registerChannelGroup(kSourceGroup),
                      EngineChannel::CENTER,
                      nullptr,
                      /*isTalkoverChannel*/ false,
                      /*isPrimaryDeck*/ false) {
    }

    ActiveState updateActiveState() override {
        m_active = true;
        return ActiveState::Active;
    }
    bool isMainMixEnabled() const override {
        return true;
    }
    bool isPflEnabled() const override {
        return false;
    }

    void process(CSAMPLE* pInOut, const int iBufferSize) override {
        for (int i = 0; i + 1 < iBufferSize; i += 2) {
            const double t = m_frame++ / 44100.0;
            const auto s = static_cast<CSAMPLE>(0.25 * std::sin(2 * M_PI * 80 * t) +
                    0.25 * std::sin(2 * M_PI * 3000 * t));
            pInOut[i] = s;
            pInOut[i + 1] = s;
        }
        SampleUtil::copy(m_last, pInOut, iBufferSize);
    }
    void collectFeatures(GroupFeatureState*) const override {
    }

    // What this channel fed the mixer on the latest callback.
    CSAMPLE m_last[kBufferSize] = {};

  private:
    long m_frame = 0;
};

class RecordBypassesMasterEqTest : public MixxxTest,
                                   public ::testing::WithParamInterface<int> {
  protected:
    void SetUp() override {
        m_pFactory = std::make_shared<ChannelHandleFactory>();
        m_pEffectsManager = std::make_unique<EffectsManager>(config(), m_pFactory);
        m_pEngineMixer = std::make_unique<EngineMixer>(config(),
                kMainGroup,
                m_pEffectsManager.get(),
                m_pFactory,
                /*bEnableSidechain*/ true);
        m_pEffectsManager->setup();
        m_pTone = new ToneChannel(m_pEngineMixer.get());
        m_pEngineMixer->addChannel(m_pTone); // takes ownership
        // No sound device in a test: what SoundManager does when it routes
        // Main to one.
        ControlObject::set(ConfigKey(kMainGroup, QStringLiteral("enabled")), 1);
        ControlObject::set(ConfigKey(QStringLiteral("[App]"), QStringLiteral("samplerate")), 44100);
        ControlObject::set(ConfigKey(kMainGroup, QStringLiteral("talkover_mix")), GetParam());
    }

    void TearDown() override {
        m_pEngineMixer.reset();
        m_pEffectsManager.reset();
    }

    void setAllBands(double db) {
        for (int band = 1; band <= kNumBands; ++band) {
            ControlProxy(kOutputEqGroup, QStringLiteral("parameter") + QString::number(band))
                    .set(db);
        }
    }

    // Enough callbacks for the effect messages to reach the engine and for
    // every gain ramp and filter to settle.
    void run() {
        for (int i = 0; i < 40; ++i) {
            m_pEngineMixer->process(kBufferSize);
        }
    }

    double maxDiff(const CSAMPLE* a, const CSAMPLE* b) const {
        double diff = 0;
        for (int i = 0; i < kBufferSize; ++i) {
            diff = std::max(diff, static_cast<double>(std::fabs(a[i] - b[i])));
        }
        return diff;
    }

    void expectRecordingAtUnityAndMainEqualized() {
        run();
        EXPECT_EQ(0.0, maxDiff(m_pEngineMixer->getSidechainBuffer(), m_pTone->m_last))
                << "the record/broadcast signal was coloured by the master EQ";
        EXPECT_TRUE(allFinite(m_pEngineMixer->getMainBuffer()))
                << "the master EQ put NaN/inf on the main output";
        EXPECT_GT(maxDiff(m_pEngineMixer->getMainBuffer(), m_pTone->m_last), 0.01)
                << "the master EQ did not reach the main output at all";
    }

    static bool allFinite(const CSAMPLE* p) {
        for (int i = 0; i < kBufferSize; ++i) {
            if (!std::isfinite(p[i])) {
                return false;
            }
        }
        return true;
    }

    static void setEqMode(int mode) {
        ControlObject::set(ConfigKey(QStringLiteral("[BiteDJ]"), QStringLiteral("eq_mode")), mode);
    }

    mixxx::ControlIndicatorTimer m_indicatorTimer;
    ControlObject m_numDecks{ConfigKey(QStringLiteral("[App]"), QStringLiteral("num_decks"))};
    ControlObject m_numSamplers{
            ConfigKey(QStringLiteral("[App]"), QStringLiteral("num_samplers"))};
    ControlObject m_numPreviewDecks{
            ConfigKey(QStringLiteral("[App]"), QStringLiteral("num_preview_decks"))};
    std::shared_ptr<ChannelHandleFactory> m_pFactory;
    std::unique_ptr<EffectsManager> m_pEffectsManager;
    std::unique_ptr<EngineMixer> m_pEngineMixer;
    ToneChannel* m_pTone = nullptr;
};

TEST_P(RecordBypassesMasterEqTest, FlatEqRecordsTheMix) {
    setAllBands(0.0);
    run();
    EXPECT_EQ(0.0, maxDiff(m_pEngineMixer->getSidechainBuffer(), m_pTone->m_last));
}

TEST_P(RecordBypassesMasterEqTest, FullBoostIsNotRecorded) {
    setAllBands(12.0);
    expectRecordingAtUnityAndMainEqualized();
}

TEST_P(RecordBypassesMasterEqTest, FullCutIsNotRecorded) {
    setEqMode(0);
    setAllBands(-12.0);
    expectRecordingAtUnityAndMainEqualized();
}

TEST_P(RecordBypassesMasterEqTest, IsolatorKillIsNotRecorded) {
    setEqMode(1);
    setAllBands(-12.0);
    expectRecordingAtUnityAndMainEqualized();
}

TEST_P(RecordBypassesMasterEqTest, MixedBandsAreNotRecorded) {
    for (int band = 1; band <= kNumBands; ++band) {
        ControlProxy(kOutputEqGroup, QStringLiteral("parameter") + QString::number(band))
                .set(band % 2 ? 12.0 : -12.0);
    }
    expectRecordingAtUnityAndMainEqualized();
}

// [Master],talkover_mix: 0 = Main, 1 = DirectMonitor, 2 = MainAndBooth. Each
// takes its own path to the sidechain copy.
INSTANTIATE_TEST_SUITE_P(MicMonitorModes,
        RecordBypassesMasterEqTest,
        ::testing::Values(0, 1, 2));

// Found while writing the tests above: in Isolator mode the bottom of LOW's or
// HIGH's travel asked the shelving biquad for -60 dB, past what it can be
// designed at, and the main output went NaN. Sweep the whole travel of every
// band in both modes, one band at a time, and the main output must stay finite.
TEST_P(RecordBypassesMasterEqTest, EveryKnobPositionKeepsTheMainOutputFinite) {
    for (int mode = 0; mode <= 1; ++mode) {
        setEqMode(mode);
        for (int band = 1; band <= kNumBands; ++band) {
            ControlProxy knob(kOutputEqGroup, QStringLiteral("parameter") + QString::number(band));
            for (double db = -12.0; db <= 12.0; db += 0.5) {
                knob.set(db);
                for (int i = 0; i < 4; ++i) {
                    m_pEngineMixer->process(kBufferSize);
                }
                ASSERT_TRUE(allFinite(m_pEngineMixer->getMainBuffer()))
                        << "mode " << mode << " band " << band << " at " << db << " dB";
                ASSERT_EQ(0.0,
                        maxDiff(m_pEngineMixer->getSidechainBuffer(), m_pTone->m_last));
            }
            knob.set(0.0);
        }
    }
}

} // namespace

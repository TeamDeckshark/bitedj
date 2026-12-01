#include "skin/waveformorientation.h"

#include <gtest/gtest.h>

#include <QSignalSpy>

#include "control/controlobject.h"
#include "test/mixxxtest.h"

namespace {

const ConfigKey kKey(QStringLiteral("[BiteDJ]"), QStringLiteral("vertical_waveforms"));

class WaveformOrientationTest : public MixxxTest {};

TEST_F(WaveformOrientationTest, IsHorizontalWithoutAnInstance) {
    EXPECT_EQ(nullptr, WaveformOrientation::tryInstance());
    EXPECT_FALSE(WaveformOrientation::isVertical());
}

TEST_F(WaveformOrientationTest, DefaultsToHorizontal) {
    WaveformOrientation orientation(config());
    EXPECT_EQ(&orientation, WaveformOrientation::tryInstance());
    EXPECT_FALSE(WaveformOrientation::isVertical());
    EXPECT_EQ(0.0, ControlObject::get(kKey));
}

TEST_F(WaveformOrientationTest, SeedsFromThePersistedValue) {
    config()->setValue(kKey, 1.0);
    WaveformOrientation orientation(config());
    EXPECT_TRUE(WaveformOrientation::isVertical());
    EXPECT_EQ(1.0, ControlObject::get(kKey));
}

TEST_F(WaveformOrientationTest, AChangePersistsAndAsksForARebuild) {
    WaveformOrientation orientation(config());
    QSignalSpy spy(&orientation, &WaveformOrientation::verticalChanged);

    ControlObject::set(kKey, 1.0);
    EXPECT_TRUE(WaveformOrientation::isVertical());
    EXPECT_EQ(1.0, config()->getValue(kKey, 0.0));
    ASSERT_EQ(1, spy.count());
    EXPECT_TRUE(spy.takeFirst().at(0).toBool());

    // Re-selecting the current orientation is not a change: no rebuild.
    ControlObject::set(kKey, 1.0);
    EXPECT_EQ(0, spy.count());

    ControlObject::set(kKey, 0.0);
    EXPECT_FALSE(WaveformOrientation::isVertical());
    EXPECT_EQ(0.0, config()->getValue(kKey, 1.0));
    ASSERT_EQ(1, spy.count());
    EXPECT_FALSE(spy.takeFirst().at(0).toBool());
}

TEST_F(WaveformOrientationTest, ForgetsItselfWhenDestroyed) {
    {
        WaveformOrientation orientation(config());
        ControlObject::set(kKey, 1.0);
        EXPECT_TRUE(WaveformOrientation::isVertical());
    }
    EXPECT_EQ(nullptr, WaveformOrientation::tryInstance());
    EXPECT_FALSE(WaveformOrientation::isVertical());
}

} // namespace

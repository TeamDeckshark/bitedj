#include "soundio/controlleraudiosetup.h"

#include <gtest/gtest.h>

#include <QDomDocument>

namespace {

using controlleraudiosetup::configHasOutputs;
using controlleraudiosetup::controllerModel;
using controlleraudiosetup::Device;
using controlleraudiosetup::findController;

bool xmlHasOutputs(const char* xml) {
    QDomDocument doc;
    EXPECT_TRUE(doc.setContent(QString::fromUtf8(xml)));
    return configHasOutputs(doc.documentElement());
}

TEST(ControllerAudioSetupTest, FindsSupportedControllers) {
    EXPECT_EQ(1, findController({{"HDMI", 8}, {"DDJ-FLX4: USB Audio", 4}}));
    EXPECT_EQ(0, findController({{"DDJ-400: USB Audio", 4}, {"HDMI", 8}}));
}

TEST(ControllerAudioSetupTest, IgnoresEverythingElse) {
    EXPECT_EQ(-1, findController({}));
    EXPECT_EQ(-1, findController({{"HDMI", 8}, {"DDJ-FLX2", 4}}));
}

TEST(ControllerAudioSetupTest, NeedsHeadphoneChannels) {
    EXPECT_EQ(-1, findController({{"DDJ-FLX4", 2}}));
}

TEST(ControllerAudioSetupTest, TwoControllersAreLeftToTheUser) {
    EXPECT_EQ(-1, findController({{"DDJ-FLX4", 4}, {"DDJ-400", 4}}));
}

TEST(ControllerAudioSetupTest, MatchesWholeModelNumber) {
    EXPECT_EQ("DDJ-400", controllerModel("Pioneer ddj-400 (hw:1,0)"));
    EXPECT_EQ("", controllerModel("DDJ-4000"));
}

TEST(ControllerAudioSetupTest, ShippedConfigHasNoOutputs) {
    EXPECT_FALSE(xmlHasOutputs(
            "<SoundManagerConfig api=\"ALSA\" samplerate=\"44100\" latency=\"3\"/>"));
}

TEST(ControllerAudioSetupTest, SavedRoutingCountsEvenIfUnplugged) {
    EXPECT_TRUE(xmlHasOutputs(
            "<SoundManagerConfig api=\"ALSA\">"
            "<SoundDevice name=\"Some interface\">"
            "<output type=\"Main\" index=\"0\" channel=\"0\" channel_count=\"2\"/>"
            "</SoundDevice></SoundManagerConfig>"));
}

} // namespace

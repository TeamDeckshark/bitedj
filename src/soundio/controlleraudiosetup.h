#pragma once

#include <QDomElement>
#include <QList>
#include <QString>

/// Bite DJ: first-run sound setup for controllers whose built-in sound card
/// has a known layout, so a new user hears music without having to find
/// Settings → Audio first.
namespace controlleraudiosetup {

/// Both supported controllers put the master output on channels 1-2 and the
/// headphone output on channels 3-4.
constexpr int kMasterChannelBase = 0;
constexpr int kHeadphonesChannelBase = 2;
constexpr int kRequiredOutputChannels = 4;

struct Device {
    QString name;
    int outputChannels;
};

/// Index of the one device that is a supported controller, or -1. Returns -1
/// for two or more matches too: which one feeds the speakers is then the DJ's
/// call, not ours.
int findController(const QList<Device>& devices);

/// The controller's name as printed on it ("DDJ-FLX4") if `deviceName` is a
/// supported controller, else an empty string.
QString controllerModel(const QString& deviceName);

/// True if a parsed soundconfig.xml routes any output, whether or not that
/// device is attached now.
bool configHasOutputs(const QDomElement& rootElement);

} // namespace controlleraudiosetup

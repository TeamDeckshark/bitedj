#include "soundio/controlleraudiosetup.h"

#include <QStringList>

namespace controlleraudiosetup {

QString controllerModel(const QString& deviceName) {
    static const QStringList kModels = {
            QStringLiteral("DDJ-FLX4"),
            QStringLiteral("DDJ-400"),
    };
    for (const QString& model : kModels) {
        const auto pos = deviceName.indexOf(model, 0, Qt::CaseInsensitive);
        if (pos < 0) {
            continue;
        }
        // Whole model number only, so a "DDJ-4000" is not taken for a DDJ-400.
        const auto end = pos + model.size();
        if (end < deviceName.size() && deviceName.at(end).isLetterOrNumber()) {
            continue;
        }
        return model;
    }
    return QString();
}

int findController(const QList<Device>& devices) {
    int found = -1;
    for (int i = 0; i < devices.size(); ++i) {
        const Device& device = devices.at(i);
        if (device.outputChannels < kRequiredOutputChannels ||
                controllerModel(device.name).isEmpty()) {
            continue;
        }
        if (found >= 0) {
            return -1;
        }
        found = i;
    }
    return found;
}

bool configHasOutputs(const QDomElement& rootElement) {
    return !rootElement.elementsByTagName(QStringLiteral("output")).isEmpty();
}

} // namespace controlleraudiosetup

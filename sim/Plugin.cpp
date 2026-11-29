// SPDX-License-Identifier: MIT
#include <QQmlExtensionPlugin>
#include <qqml.h>
#include "GalaxySimItem.h"

class GalaxySimPlugin : public QQmlExtensionPlugin {
    Q_OBJECT
    Q_PLUGIN_METADATA(IID QQmlExtensionInterface_iid)
public:
    void registerTypes(const char* uri) override {
        qmlRegisterType<GalaxySimItem>(uri, 1, 0, "GalaxySimulation");
    }
};

#include "Plugin.moc"

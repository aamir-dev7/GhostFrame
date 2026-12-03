#include "sensor_plugin.h"

namespace ce::hardware_sensors {

struct LibreHardwareMonitorPlugin::Impl {};

bool ParseBridgeMessage(std::string_view, BridgeMessage& message) {
    message = {};
    return false;
}

bool IsSnapshotFresh(const HardwareSensorSnapshot&, uint64_t, uint32_t) {
    return false;
}

LibreHardwareMonitorPlugin::LibreHardwareMonitorPlugin(const HardwareSensorsConfig&) {}
LibreHardwareMonitorPlugin::~LibreHardwareMonitorPlugin() = default;

bool LibreHardwareMonitorPlugin::Start() {
    return false;
}

void LibreHardwareMonitorPlugin::Poll() {}

HardwareSensorSnapshot LibreHardwareMonitorPlugin::GetSnapshot() const {
    return {};
}

}

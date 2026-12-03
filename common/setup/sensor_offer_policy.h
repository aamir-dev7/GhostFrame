#pragma once

#include "common/config/config.h"

namespace ce::setup {

inline bool SensorDriverOfferDue(const HardwareSensorsConfig& sensors, bool sensorLibraryPresent,
                                 bool driverInstalled, bool promptSuppressed) {
    if (sensors.enabled == "off" || !sensorLibraryPresent)
        return false;
    if (sensors.cpuTemperature == "off" && sensors.cpuPackagePower == "off" && sensors.cpuCoreClock == "off")
        return false;
    return !driverInstalled && !promptSuppressed;
}

}

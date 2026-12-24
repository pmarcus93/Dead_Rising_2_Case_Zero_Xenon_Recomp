// The system's own word for how hot the machine is: for the performance panel
// (perf_stats.cpp) and, on the iPad, the log (main.cpp prints it every 10 s).
//
// WHY. An iPad has no fan: it cools itself by slowing the processors, and a frame time from
// a hot iPad is not comparable with one from a cool one. Low Power Mode slows them too, and
// looks the same from inside the game. Without these two words in the log, a scene that got
// slower over ten minutes could be heat, a setting or a defect.
#import <Foundation/Foundation.h>

#include "device_heat.h"

const char* DeviceHeat_Name()
{
    @autoreleasepool
    {
        switch (NSProcessInfo.processInfo.thermalState)
        {
            case NSProcessInfoThermalStateNominal: return "nominal";
            case NSProcessInfoThermalStateFair: return "fair";
            case NSProcessInfoThermalStateSerious: return "serious";
            case NSProcessInfoThermalStateCritical: return "critical";
        }
        return "unknown";
    }
}

bool DeviceHeat_LowPowerMode()
{
    @autoreleasepool
    {
        return NSProcessInfo.processInfo.lowPowerModeEnabled;
    }
}

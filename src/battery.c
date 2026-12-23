#include "battery.h"

#include <CoreFoundation/CoreFoundation.h>
#include <IOKit/ps/IOPSKeys.h>
#include <IOKit/ps/IOPowerSources.h>

static bool is_string(CFDictionaryRef source, CFStringRef key, CFStringRef want) {
    CFTypeRef value = CFDictionaryGetValue(source, key);
    return value != NULL && CFEqual(value, want);
}

static bool get_int(CFDictionaryRef source, CFStringRef key, int *value) {
    CFTypeRef number = CFDictionaryGetValue(source, key);
    return number != NULL && CFGetTypeID(number) == CFNumberGetTypeID() &&
           CFNumberGetValue(number, kCFNumberIntType, value);
}

static bool read_source(CFDictionaryRef source, bc_battery *battery) {
    int current, max;
    if (source == NULL || !is_string(source, CFSTR(kIOPSTypeKey), CFSTR(kIOPSInternalBatteryType)) ||
        !get_int(source, CFSTR(kIOPSCurrentCapacityKey), &current) ||
        !get_int(source, CFSTR(kIOPSMaxCapacityKey), &max) || max <= 0) {
        return false;
    }
    CFTypeRef charging = CFDictionaryGetValue(source, CFSTR(kIOPSIsChargingKey));
    battery->percent = current * 100 / max;
    battery->plugged_in = is_string(source, CFSTR(kIOPSPowerSourceStateKey), CFSTR(kIOPSACPowerValue));
    battery->charging = charging != NULL && CFEqual(charging, kCFBooleanTrue);
    return true;
}

bool bc_read_battery(bc_battery *battery) {
    bool found = false;
    CFTypeRef info = IOPSCopyPowerSourcesInfo();
    if (info == NULL) return false;
    CFArrayRef sources = IOPSCopyPowerSourcesList(info);
    if (sources != NULL) {
        for (CFIndex i = 0; i < CFArrayGetCount(sources) && !found; i++) {
            found = read_source(IOPSGetPowerSourceDescription(info, CFArrayGetValueAtIndex(sources, i)), battery);
        }
        CFRelease(sources);
    }
    CFRelease(info);
    return found;
}

#ifndef BATTCAP_BATTERY_H
#define BATTCAP_BATTERY_H

#include <stdbool.h>

typedef struct {
    int percent;
    bool plugged_in;
    bool charging;
} bc_battery;

/* Returns false when the Mac has no internal battery. */
bool bc_read_battery(bc_battery *battery);

#endif

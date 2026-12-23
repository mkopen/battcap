#include "describe.h"

#include <stdio.h>

void bc_describe_battery(const bc_battery *battery, char *text, size_t size) {
    const char *power = battery->charging     ? "charging"
                        : battery->plugged_in ? "plugged in, not charging"
                                              : "on battery power";
    snprintf(text, size, "%d%%, %s", battery->percent, power);
}

static const char *explain(const bc_battery *battery, int limit, bc_active active, int active_limit) {
    /* On battery power macOS may drop the limit until the next plug-in. */
    if (!battery->plugged_in) return "applies when you plug in";
    if (active == BC_ACTIVE_UNKNOWN) return "set, but battcap can't tell if macOS is applying it";
    if (active == BC_ACTIVE_NO || active_limit != limit) return "set, macOS can take a few minutes to apply it";
    if (battery->charging) {
        return battery->percent > limit ? "on, but macOS is charging past it, which it sometimes does"
                                        : "on, charging will stop there";
    }
    if (battery->percent > limit) return "on, the battery is above it and won't charge";
    /* macOS takes about a minute to start, and can also stop a few percent short. */
    if (battery->percent < limit) return "on, battery is below it";
    return "on, holding there";
}

void bc_describe_limit(const bc_battery *battery, const bc_state *state, bc_active active, int active_limit, char *text,
                       size_t size) {
    if (!state->enabled) {
        snprintf(text, size, "off, charges to 100%%");
    } else {
        snprintf(text, size, "%d%%, %s", state->limit, explain(battery, state->limit, active, active_limit));
    }
}

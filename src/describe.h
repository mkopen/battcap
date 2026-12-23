#ifndef BATTCAP_DESCRIBE_H
#define BATTCAP_DESCRIBE_H

#include "backend.h"
#include "battery.h"

/* Both write one line of plain English, without a newline. */
void bc_describe_battery(const bc_battery *battery, char *text, size_t size);

/* `active_limit` is only read for BC_ACTIVE_YES. */
void bc_describe_limit(const bc_battery *battery, const bc_state *state, bc_active active, int active_limit, char *text,
                       size_t size);

#endif

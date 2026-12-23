#ifndef BATTCAP_BATTLIMIT_H
#define BATTCAP_BATTLIMIT_H

#include "backend.h"

/*
 * Reads the output of `pmset -g battlimit`, which lists the limits macOS is
 * enforcing. `limit` is set for BC_ACTIVE_YES. Unfamiliar output is
 * BC_ACTIVE_UNKNOWN, never BC_ACTIVE_NO.
 */
bc_active bc_parse_battlimit(const char *output, int *limit);

#endif

#ifndef BATTCAP_LIMIT_H
#define BATTCAP_LIMIT_H

#include "backend.h"

#define BC_MIN_LIMIT 10
#define BC_MAX_LIMIT 99

typedef enum {
    BC_OK,
    BC_NEEDS_ADMIN,
    BC_FAILED,
} bc_result;

/*
 * Accepts BC_MIN_LIMIT to BC_MAX_LIMIT, or 100 for no limit, with or without
 * a percent sign.
 */
bool bc_parse_limit(const char *text, int *limit);

/* Picks the first backend that works on this Mac, or NULL with one reason per line. */
const bc_backend *bc_find_backend(const bc_backend *const *list, size_t count, bc_error *err);

/*
 * Both do nothing if the Mac is already in the requested state. `admin` says
 * whether battcap is running with admin access.
 */
bc_result bc_set_limit(const bc_backend *b, int limit, bool admin, bc_error *err);
bc_result bc_turn_off(const bc_backend *b, bool admin, bc_error *err);

/* Supplied by main.c, and by the tests so that they don't have to wait. */
void bc_pause(unsigned milliseconds);

#endif

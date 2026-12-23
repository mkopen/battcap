#include "limit.h"

#include <stdarg.h>
#include <stdio.h>

/* macOS applies a change asynchronously, so each write gets 1 second to show up. */
#define SETTLE_CHECKS 10
#define SETTLE_INTERVAL_MS 100

/*
 * The first time a Mac loads an exact limit, macOS records the date and
 * replaces the limit with 80%. It only does that once, so write it again.
 */
#define MAX_WRITES 3

bool bc_fail(bc_error *err, const char *fmt, ...) {
    va_list args;
    va_start(args, fmt);
    vsnprintf(err->text, sizeof err->text, fmt, args);
    va_end(args);
    return false;
}

bool bc_parse_limit(const char *text, int *limit) {
    int value = 0;
    const char *p = text;
    for (; *p >= '0' && *p <= '9'; p++) {
        value = value * 10 + (*p - '0');
        if (value > 100) return false;
    }
    if (p == text || (p[0] == '%' && p[1] != '\0') || (p[0] != '%' && p[0] != '\0')) return false;
    if (value != 100 && (value < BC_MIN_LIMIT || value > BC_MAX_LIMIT)) return false;
    *limit = value;
    return true;
}

static bool matches(const bc_state *state, bool enabled, int limit) {
    return state->enabled == enabled && (!enabled || state->limit == limit);
}

typedef enum { SETTLED, NOT_KEPT, UNREADABLE } settled;

/* A successful write is not proof, so read the limit back until it matches. */
static settled wait_for(const bc_backend *b, bool enabled, int limit, bc_error *err) {
    bc_state state;
    for (int i = 0; i < SETTLE_CHECKS; i++) {
        if (i > 0) bc_pause(SETTLE_INTERVAL_MS);
        if (!b->get(b->ctx, &state, err)) return UNREADABLE;
        if (matches(&state, enabled, limit)) return SETTLED;
    }
    if (state.enabled) {
        bc_fail(err, "macOS did not keep the change, the limit is %d%%", state.limit);
    } else {
        bc_fail(err, "macOS did not keep the change, the limit is off");
    }
    return NOT_KEPT;
}

const bc_backend *bc_find_backend(const bc_backend *const *list, size_t count, bc_error *err) {
    size_t used = 0;
    err->text[0] = '\0';
    for (size_t i = 0; i < count; i++) {
        bc_error reason;
        if (list[i]->probe(list[i]->ctx, &reason)) return list[i];
        int added = snprintf(err->text + used, sizeof err->text - used, "%s%s", i > 0 ? "\n" : "", reason.text);
        if (added > 0) used += (size_t)added;
        if (used >= sizeof err->text) break;
    }
    return NULL;
}

/* BC_OK means nothing stands in the way of the first write. */
static bc_result check_access(const bc_backend *b, int limit, bool admin, bc_error *err) {
    bc_access access = b->access(b->ctx, limit, err);
    if (access == BC_ACCESS_NONE) return BC_FAILED;
    if (access == BC_ACCESS_ADMIN && !admin) {
        bc_fail(err, "this needs admin access");
        return BC_NEEDS_ADMIN;
    }
    return BC_OK;
}

bc_result bc_set_limit(const bc_backend *b, int limit, bool admin, bc_error *err) {
    bc_state state;

    if (limit < BC_MIN_LIMIT || limit > BC_MAX_LIMIT) {
        bc_fail(err, "limit must be from %d to %d", BC_MIN_LIMIT, BC_MAX_LIMIT);
        return BC_FAILED;
    }
    if (!b->get(b->ctx, &state, err)) return BC_FAILED;
    if (matches(&state, true, limit)) return BC_OK;
    bc_result allowed = check_access(b, limit, admin, err);
    if (allowed != BC_OK) return allowed;

    bool enable = !state.enabled && b->enable != NULL;
    if (enable && !b->enable(b->ctx, err)) return BC_FAILED;
    settled result = NOT_KEPT;
    for (int i = 0; i < MAX_WRITES && result == NOT_KEPT; i++) {
        if (!b->set(b->ctx, limit, err)) {
            /* Do not leave behind the default level, which nobody asked for. */
            bc_error ignored;
            if (enable) b->disable(b->ctx, &ignored);
            return BC_FAILED;
        }
        result = wait_for(b, true, limit, err);
    }
    return result == SETTLED ? BC_OK : BC_FAILED;
}

bc_result bc_turn_off(const bc_backend *b, bool admin, bc_error *err) {
    bc_state state;
    int active_limit = 0;

    if (!b->get(b->ctx, &state, err)) return BC_FAILED;
    bool leftover = !state.enabled && b->active(b->ctx, &active_limit) == BC_ACTIVE_YES;
    if (!state.enabled && !leftover) return BC_OK;
    bc_result allowed = check_access(b, 100, admin, err);
    if (allowed != BC_OK) return allowed;

    /*
     * macOS can still enforce a limit it reports as off. It only lets go of
     * one it believes is on, so turn it on before turning it off.
     */
    if (leftover && b->enable != NULL && !b->enable(b->ctx, err)) return BC_FAILED;
    if (!b->disable(b->ctx, err)) return BC_FAILED;
    return wait_for(b, false, 0, err) == SETTLED ? BC_OK : BC_FAILED;
}

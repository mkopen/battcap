#ifndef BATTCAP_BACKEND_H
#define BATTCAP_BACKEND_H

#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>

#define BC_ERR_LEN 512

typedef struct {
    char text[BC_ERR_LEN];
} bc_error;

/* Always returns false, so a failing function can `return bc_fail(...)`. */
bool bc_fail(bc_error *err, const char *fmt, ...) __attribute__((format(printf, 2, 3)));

typedef struct {
    bool enabled;
    int limit; /* only meaningful while enabled */
} bc_state;

typedef enum {
    BC_ACTIVE_UNKNOWN, /* macOS gave an answer battcap does not understand */
    BC_ACTIVE_NO,
    BC_ACTIVE_YES,
} bc_active;

typedef enum {
    BC_ACCESS_NONE, /* this Mac cannot do it, the reason is in `err` */
    BC_ACCESS_FREE,
    BC_ACCESS_ADMIN,
} bc_access;

/*
 * One way of controlling the charge limit. A Mac that needs a different
 * mechanism gets a new backend; limit.c and main.c stay as they are.
 *
 * Functions return false and fill `err` on failure.
 */
typedef struct bc_backend {
    void *ctx;

    /* Fails with the reason when this Mac cannot be controlled. Read-only. */
    bool (*probe)(void *ctx, bc_error *err);
    /*
     * Prints whether each part it relies on is still there, and returns whether
     * all of them are. Read-only. People post this in public, so it must not
     * print anything personal.
     */
    bool (*check)(void *ctx, FILE *out);
    /* What it takes to set `limit`, or to remove it for 100. Read-only. */
    bc_access (*access)(void *ctx, int limit, bc_error *err);

    /* The limit the Mac has accepted. */
    bool (*get)(void *ctx, bc_state *state, bc_error *err);
    /* The limit being enforced right now, which can lag behind get. */
    bc_active (*active)(void *ctx, int *limit);

    /* Turns the feature on at its default level. NULL if `set` does that. */
    bool (*enable)(void *ctx, bc_error *err);
    bool (*disable)(void *ctx, bc_error *err);
    bool (*set)(void *ctx, int limit, bc_error *err);

    /* Something to know after setting a limit, or NULL. */
    const char *note;
} bc_backend;

/* Apple's built-in charge limit, through the private PowerUI framework. */
const bc_backend *bc_powerui_backend(void);

#endif

/*
 * Limits held by the SMC, for Macs without Apple's built-in charge limit.
 * There are three generations, told apart by which settings the chip has:
 *
 *   bfF0, bfD0, bfE0  Apple silicon with 2026 firmware on macOS 15.8
 *   CHWA              Apple silicon with 2023 firmware, only 80%
 *   BCLM              Intel
 *
 * The Apple silicon firmware in between can only switch charging on and off.
 * A limit there needs a program that keeps watching the battery, so battcap
 * does not support it.
 */
#include "smc.h"

/* Charging starts again this far below the limit. */
#define RESUME_GAP 2

#define INTEL_MIN 50

typedef enum { NO_LIMIT, MANAGED, EIGHTY, INTEL } generation;

static const uint8_t OFF = 0, MANAGED_ON = 2, EIGHTY_ON = 1, INTEL_OFF = 100;

static bool has(const bc_smc *smc, const char *key, size_t size) {
    uint8_t bytes[4];
    return smc->read(smc->ctx, key, bytes, size);
}

static generation find_generation(const bc_smc *smc) {
    if (has(smc, "bfF0", 1) && has(smc, "bfD0", 4) && has(smc, "bfE0", 4)) return MANAGED;
    if (has(smc, "CHWA", 1)) return EIGHTY;
    if (has(smc, "BCLM", 1)) return INTEL;
    return NO_LIMIT;
}

static bool smc_probe(void *ctx, bc_error *err) {
    const bc_smc *smc = ctx;
    if (find_generation(smc) != NO_LIMIT) return true;
    if (has(smc, "CHTE", 4) || has(smc, "CH0B", 1)) {
        return bc_fail(err, "the charging chip needs a background program to hold a limit, which battcap does not use");
    }
    return bc_fail(err, "the charging chip has no limit that battcap can use");
}

static bc_access smc_access(void *ctx, int limit, bc_error *err) {
    generation g = find_generation(ctx);
    if (g == EIGHTY && limit != 80 && limit != 100) {
        bc_fail(err, "this Mac can only stop at 80%%");
        return BC_ACCESS_NONE;
    }
    if (g == INTEL && limit < INTEL_MIN) {
        bc_fail(err, "this Mac can only stop at %d%% or higher", INTEL_MIN);
        return BC_ACCESS_NONE;
    }
    return BC_ACCESS_ADMIN;
}

static bool smc_get(void *ctx, bc_state *state, bc_error *err) {
    const bc_smc *smc = ctx;
    uint8_t mode, level[4];
    bool ok = false;
    *state = (bc_state){false, 100};

    switch (find_generation(smc)) {
    case MANAGED:
        ok = smc->read(smc->ctx, "bfF0", &mode, 1) && smc->read(smc->ctx, "bfD0", level, sizeof level);
        if (ok && level[1] == 0 && level[2] == 0 && level[3] == 0) {
            *state = (bc_state){mode == MANAGED_ON, level[0]};
        } else {
            ok = ok && mode != MANAGED_ON;
        }
        break;
    case EIGHTY:
        ok = smc->read(smc->ctx, "CHWA", &mode, 1);
        *state = (bc_state){ok && mode == EIGHTY_ON, 80};
        break;
    case INTEL:
        ok = smc->read(smc->ctx, "BCLM", &mode, 1);
        *state = (bc_state){ok && mode > 0 && mode < INTEL_OFF, ok ? mode : INTEL_OFF};
        break;
    case NO_LIMIT:
        break;
    }
    return ok || bc_fail(err, "could not read the limit from the charging chip");
}

/* The chip applies a limit as soon as it has it. */
static bc_active smc_active(void *ctx, int *limit) {
    bc_state state;
    bc_error ignored;
    if (!smc_get(ctx, &state, &ignored)) return BC_ACTIVE_UNKNOWN;
    *limit = state.limit;
    return state.enabled ? BC_ACTIVE_YES : BC_ACTIVE_NO;
}

static bool smc_set(void *ctx, int limit, bc_error *err) {
    const bc_smc *smc = ctx;
    uint8_t upper[4] = {(uint8_t)limit}, lower[4] = {(uint8_t)(limit - RESUME_GAP)};
    bool ok = false;

    switch (find_generation(smc)) {
    case MANAGED:
        /* The chip only takes new levels while the limit is off. */
        ok = smc->write(smc->ctx, "bfF0", &OFF, 1) && smc->write(smc->ctx, "bfD0", upper, sizeof upper) &&
             smc->write(smc->ctx, "bfE0", lower, sizeof lower) && smc->write(smc->ctx, "bfF0", &MANAGED_ON, 1);
        break;
    case EIGHTY:
        ok = limit == 80 && smc->write(smc->ctx, "CHWA", &EIGHTY_ON, 1);
        break;
    case INTEL:
        ok = limit >= INTEL_MIN && smc->write(smc->ctx, "BCLM", upper, 1);
        break;
    case NO_LIMIT:
        break;
    }
    return ok || bc_fail(err, "the charging chip did not accept the limit, run `battcap` to see where it is now");
}

static bool smc_disable(void *ctx, bc_error *err) {
    const bc_smc *smc = ctx;
    bool ok = false;

    switch (find_generation(smc)) {
    case MANAGED:
        ok = smc->write(smc->ctx, "bfF0", &OFF, 1);
        break;
    case EIGHTY:
        ok = smc->write(smc->ctx, "CHWA", &OFF, 1);
        break;
    case INTEL:
        ok = smc->write(smc->ctx, "BCLM", &INTEL_OFF, 1);
        break;
    case NO_LIMIT:
        break;
    }
    return ok || bc_fail(err, "the charging chip did not remove the limit");
}

static bool smc_check(void *ctx, FILE *out) {
    static const struct {
        const char *key;
        size_t size;
    } known[] = {{"bfF0", 1}, {"bfD0", 4}, {"bfE0", 4}, {"CHWA", 1}, {"BCLM", 1}, {"CHTE", 4}, {"CH0B", 1}};
    bc_state state;
    bc_error err;
    bool any = false;

    fputs("\nCharging chip\n  --  settings found:", out);
    for (size_t i = 0; i < sizeof known / sizeof *known; i++) {
        if (!has(ctx, known[i].key, known[i].size)) continue;
        fprintf(out, " %s", known[i].key);
        any = true;
    }
    fputs(any ? "\n" : " none\n", out);
    if (!smc_probe(ctx, &err) || !smc_get(ctx, &state, &err)) {
        fprintf(out, "  no  %s\n", err.text);
        return false;
    }
    if (state.enabled) {
        fprintf(out, "  ok  limit reads as %d%%\n", state.limit);
    } else {
        fputs("  ok  limit reads as off\n", out);
    }
    return true;
}

bc_backend bc_smc_backend(const bc_smc *smc) {
    return (bc_backend){
        .ctx = (void *)(uintptr_t)smc,
        .probe = smc_probe,
        .check = smc_check,
        .access = smc_access,
        .get = smc_get,
        .active = smc_active,
        .disable = smc_disable,
        .set = smc_set,
        .note = "This Mac can forget the limit when it restarts, so check with `battcap` after that.",
    };
}

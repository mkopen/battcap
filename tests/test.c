/* Runs against a fake Mac, so it never touches real charging settings. */
#include "battlimit.h"
#include "describe.h"
#include "limit.h"
#include "smc.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failures;

#define CHECK(condition)                                                  \
    do {                                                                  \
        if (!(condition)) {                                               \
            fprintf(stderr, "%s:%d: %s\n", __func__, __LINE__, #condition); \
            failures++;                                                   \
        }                                                                 \
    } while (0)

typedef struct {
    bool unsupported, exact, admin, get_fails, write_fails, ignores_writes;
    int reload_delay; /* reads before an exact limit shows up */
    int resets;       /* exact writes that macOS replaces with 80% */
    bc_state state;
    bc_active active;
    int pending;
    int writes;
    char log[64];
} fake;

static void wrote(fake *f, const char *what) {
    f->writes++;
    strlcat(f->log, what, sizeof f->log);
}

static bool fake_probe(void *ctx, bc_error *err) {
    return !((fake *)ctx)->unsupported || bc_fail(err, "unsupported");
}
static bc_access fake_access(void *ctx, int limit, bc_error *err) {
    if (limit >= 80 && limit % 5 == 0) return BC_ACCESS_FREE;
    if (((fake *)ctx)->exact) return BC_ACCESS_ADMIN;
    bc_fail(err, "not offered");
    return BC_ACCESS_NONE;
}
static bool fake_get(void *ctx, bc_state *state, bc_error *err) {
    fake *f = ctx;
    if (f->get_fails) return bc_fail(err, "read failed");
    if (f->pending != 0 && f->reload_delay-- <= 0) {
        f->state.limit = f->pending;
        f->pending = 0;
    }
    *state = f->state;
    return true;
}
static bc_active fake_active(void *ctx, int *limit) {
    *limit = 80;
    return ((fake *)ctx)->active;
}
static bool fake_enable(void *ctx, bc_error *err) {
    fake *f = ctx;
    (void)err;
    wrote(f, "enable ");
    f->state = (bc_state){true, 80};
    return true;
}
static bool fake_disable(void *ctx, bc_error *err) {
    fake *f = ctx;
    wrote(f, "disable ");
    if (f->write_fails) return bc_fail(err, "write failed");
    if (!f->ignores_writes) f->state.enabled = false;
    return true;
}
static bool fake_set(void *ctx, int limit, bc_error *err) {
    fake *f = ctx;
    wrote(f, "set ");
    if (f->write_fails) return bc_fail(err, "write failed");
    if (f->resets > 0) {
        f->resets--;
        f->pending = 80;
    } else if (!f->ignores_writes) {
        f->pending = limit;
    }
    return true;
}
void bc_pause(unsigned milliseconds) { (void)milliseconds; }

static bc_backend backend_for(fake *f) {
    return (bc_backend){
        .ctx = f,
        .probe = fake_probe,
        .access = fake_access,
        .get = fake_get,
        .active = fake_active,
        .enable = fake_enable,
        .disable = fake_disable,
        .set = fake_set,
    };
}

static bc_result set(fake *f, int limit, bc_error *err) {
    bc_backend b = backend_for(f);
    return bc_set_limit(&b, limit, f->admin, err);
}
static bc_result off(fake *f, bc_error *err) {
    bc_backend b = backend_for(f);
    return bc_turn_off(&b, f->admin, err);
}

static void test_parse_limit(void) {
    static const char *const bad[] = {"", "%", "0", "9", "101", "-80", "+80", "80%%", "80%x", " 80", "80 ", "8e1", "60.5",
                                      "abc", "99999999999999999999", "4294967376"};
    int limit = -1;
    for (size_t i = 0; i < sizeof bad / sizeof *bad; i++) CHECK(!bc_parse_limit(bad[i], &limit));
    CHECK(limit == -1);
    CHECK(bc_parse_limit("10", &limit) && limit == 10);
    CHECK(bc_parse_limit("99", &limit) && limit == 99);
    CHECK(bc_parse_limit("80%", &limit) && limit == 80);
    CHECK(bc_parse_limit("100", &limit) && limit == 100);
}

static void test_preset_needs_no_admin(void) {
    fake f = {0};
    bc_error err;
    CHECK(set(&f, 85, &err) == BC_OK);
    CHECK(f.state.enabled && f.state.limit == 85);
    CHECK(strcmp(f.log, "enable set ") == 0);
}

static void test_change_while_enabled(void) {
    fake f = {.state = {true, 80}};
    bc_error err;
    CHECK(set(&f, 90, &err) == BC_OK);
    CHECK(strcmp(f.log, "set ") == 0);
}

static void test_exact(void) {
    fake f = {.exact = true, .admin = true, .reload_delay = 5};
    bc_error err;
    CHECK(set(&f, 60, &err) == BC_OK);
    CHECK(f.state.enabled && f.state.limit == 60);
    CHECK(strcmp(f.log, "enable set ") == 0);
}

/* macOS replaces the first exact limit a Mac ever gets with 80%. */
static void test_first_exact_limit_is_reset(void) {
    fake on = {.exact = true, .admin = true, .resets = 1, .state = {true, 80}};
    fake was_off = {.exact = true, .admin = true, .resets = 1};
    fake never = {.exact = true, .admin = true, .resets = 1000};
    bc_error err;
    CHECK(set(&on, 60, &err) == BC_OK && on.state.limit == 60);
    CHECK(strcmp(on.log, "set set ") == 0);
    CHECK(set(&was_off, 60, &err) == BC_OK && was_off.state.limit == 60);
    CHECK(set(&never, 60, &err) == BC_FAILED && strstr(err.text, "80%") != NULL);
    CHECK(never.writes < 10);
}

static void test_refusals_write_nothing(void) {
    fake no_admin = {.exact = true}, old_macos = {.admin = true};
    fake unreadable = {.get_fails = true}, range = {.exact = true, .admin = true};
    bc_error err;
    CHECK(set(&no_admin, 60, &err) == BC_NEEDS_ADMIN && no_admin.writes == 0);
    CHECK(set(&no_admin, 83, &err) == BC_NEEDS_ADMIN && no_admin.writes == 0);
    CHECK(set(&old_macos, 60, &err) == BC_FAILED && old_macos.writes == 0);
    CHECK(set(&unreadable, 80, &err) == BC_FAILED && unreadable.writes == 0);
    CHECK(set(&range, 9, &err) == BC_FAILED && set(&range, 100, &err) == BC_FAILED && range.writes == 0);
}

static void test_unchanged_writes_nothing(void) {
    fake same = {.state = {true, 60}}, already_off = {.active = BC_ACTIVE_NO}, unsure = {.active = BC_ACTIVE_UNKNOWN};
    bc_error err;
    CHECK(set(&same, 60, &err) == BC_OK && same.writes == 0);
    CHECK(off(&already_off, &err) == BC_OK && already_off.writes == 0);
    CHECK(off(&unsure, &err) == BC_OK && unsure.writes == 0);
}

static void test_failures_are_reported(void) {
    fake broken = {.write_fails = true}, ignored = {.ignores_writes = true};
    fake stuck = {.ignores_writes = true, .state = {true, 70}};
    bc_error err;
    CHECK(set(&broken, 85, &err) == BC_FAILED && strcmp(err.text, "write failed") == 0);
    CHECK(strcmp(broken.log, "enable set disable ") == 0);
    CHECK(set(&ignored, 85, &err) == BC_FAILED && strstr(err.text, "80%") != NULL);
    CHECK(off(&stuck, &err) == BC_FAILED && strstr(err.text, "70%") != NULL);
}

static void test_off(void) {
    fake on = {.state = {true, 60}}, leftover = {.active = BC_ACTIVE_YES};
    bc_error err;
    CHECK(off(&on, &err) == BC_OK && !on.state.enabled && strcmp(on.log, "disable ") == 0);
    CHECK(off(&leftover, &err) == BC_OK && strcmp(leftover.log, "enable disable ") == 0);
}

#define ROW(ended, reason, soc) \
    "{ Terminated = " ended "; chargeSocLimitDrain = 1; chargeSocLimitReason = " reason "; chargeSocLimitSoc = " soc "; }"
#define LIST(rows) "Battery level limits:\n(\n" rows "\n)\n"

static void test_parse_battlimit(void) {
    static const struct {
        const char *output;
        bc_active want;
        int limit;
    } cases[] = {
        {"No battery level limits set\n", BC_ACTIVE_NO, 0},
        {LIST(""), BC_ACTIVE_NO, 0},
        {LIST(ROW("0", "manualChargeLimit", "55")), BC_ACTIVE_YES, 55},
        {LIST(ROW("0", "\"manualChargeLimit\"", "55")), BC_ACTIVE_YES, 55},
        {LIST(ROW("0", "other", "80") ",\n" ROW("0", "manualChargeLimit", "60")), BC_ACTIVE_YES, 60},
        {LIST(ROW("1", "manualChargeLimit", "55")), BC_ACTIVE_NO, 0},
        {LIST(ROW("0", "other", "80")), BC_ACTIVE_NO, 0},
        {LIST(ROW("0", "manualChargeLimit", "70") "," ROW("0", "manualChargeLimit", "70")), BC_ACTIVE_YES, 70},
        {"Battery level limits:\n{ Terminated = 0; }\n", BC_ACTIVE_UNKNOWN, 0},
        {LIST("text"), BC_ACTIVE_UNKNOWN, 0},
        {LIST(ROW("0", "manualChargeLimit", "55") "," ROW("0", "manualChargeLimit", "70")), BC_ACTIVE_UNKNOWN, 0},
        {LIST(ROW("0", "manualChargeLimit", "101")), BC_ACTIVE_UNKNOWN, 0},
        {LIST(ROW("0", "manualChargeLimit", "x")), BC_ACTIVE_UNKNOWN, 0},
        {LIST("{ Terminated = 0; }"), BC_ACTIVE_UNKNOWN, 0},
        {"Battery level limits:\n(\n{ Terminated = 0;", BC_ACTIVE_UNKNOWN, 0},
        {"Battery level limits:", BC_ACTIVE_UNKNOWN, 0},
        {"Usage: pmset", BC_ACTIVE_UNKNOWN, 0},
        {"", BC_ACTIVE_UNKNOWN, 0},
    };
    for (size_t i = 0; i < sizeof cases / sizeof *cases; i++) {
        int limit = 0;
        bc_active got = bc_parse_battlimit(cases[i].output, &limit);
        if (got != cases[i].want || (got == BC_ACTIVE_YES && limit != cases[i].limit)) {
            fprintf(stderr, "battlimit case %zu: got %d, limit %d\n", i, got, limit);
            failures++;
        }
    }
}

/* A charging chip with up to three settings. */
typedef struct {
    struct {
        const char *key;
        size_t size;
        uint8_t bytes[4];
    } keys[3];
    const char *stuck; /* a setting that refuses writes */
    bool admin;
    char log[64];
} chip;

static int find_key(chip *c, const char *key, size_t size) {
    for (int i = 0; i < 3; i++) {
        if (c->keys[i].key != NULL && strcmp(c->keys[i].key, key) == 0 && c->keys[i].size == size) return i;
    }
    return -1;
}
static bool chip_read(void *ctx, const char *key, uint8_t *bytes, size_t size) {
    int i = find_key(ctx, key, size);
    if (i >= 0) memcpy(bytes, ((chip *)ctx)->keys[i].bytes, size);
    return i >= 0;
}
static bool chip_write(void *ctx, const char *key, const uint8_t *bytes, size_t size) {
    chip *c = ctx;
    char entry[16];
    int i = find_key(c, key, size);
    if (i < 0 || !c->admin || (c->stuck != NULL && strcmp(c->stuck, key) == 0)) return false;
    memcpy(c->keys[i].bytes, bytes, size);
    snprintf(entry, sizeof entry, "%s=%d ", key, bytes[0]);
    strlcat(c->log, entry, sizeof c->log);
    return true;
}

#define CHIP(...) {.keys = {__VA_ARGS__}, .admin = true}
#define MANAGED_KEYS {"bfF0", 1, {0}}, {"bfD0", 4, {0}}, {"bfE0", 4, {0}}

static void test_smc_generations(void) {
    static const struct {
        const char *name;
        chip start;
        int limit;
        bc_result want;
        const char *set_log, *off_log;
    } cases[] = {
        {"managed", CHIP(MANAGED_KEYS), 60, BC_OK, "bfF0=0 bfD0=60 bfE0=58 bfF0=2 ", "bfF0=0 "},
        {"managed low", CHIP(MANAGED_KEYS), 10, BC_OK, "bfF0=0 bfD0=10 bfE0=8 bfF0=2 ", "bfF0=0 "},
        {"eighty", CHIP({"CHWA", 1, {0}}), 80, BC_OK, "CHWA=1 ", "CHWA=0 "},
        {"eighty, other level", CHIP({"CHWA", 1, {0}}), 70, BC_FAILED, "", NULL},
        {"intel", CHIP({"BCLM", 1, {100}}), 77, BC_OK, "BCLM=77 ", "BCLM=100 "},
        {"intel, too low", CHIP({"BCLM", 1, {100}}), 49, BC_FAILED, "", NULL},
        {"intel, lowest", CHIP({"BCLM", 1, {100}}), 50, BC_OK, "BCLM=50 ", "BCLM=100 "},
    };
    for (size_t i = 0; i < sizeof cases / sizeof *cases; i++) {
        chip c = cases[i].start;
        bc_smc smc = {&c, chip_read, chip_write};
        bc_backend b = bc_smc_backend(&smc);
        bc_state state;
        bc_error err;
        int active = 0;
        bool ok = b.probe(b.ctx, &err) && b.get(b.ctx, &state, &err) && !state.enabled;

        c.admin = false;
        bc_result refused = bc_set_limit(&b, cases[i].limit, c.admin, &err);
        ok = ok && refused == (cases[i].want == BC_OK ? BC_NEEDS_ADMIN : BC_FAILED) && c.log[0] == '\0';

        c.admin = true;
        ok = ok && bc_set_limit(&b, cases[i].limit, c.admin, &err) == cases[i].want && strcmp(c.log, cases[i].set_log) == 0;
        if (cases[i].want == BC_OK) {
            ok = ok && b.active(b.ctx, &active) == BC_ACTIVE_YES && active == cases[i].limit;
            ok = ok && bc_set_limit(&b, cases[i].limit, c.admin, &err) == BC_OK && strcmp(c.log, cases[i].set_log) == 0;
            c.admin = false;
            ok = ok && bc_turn_off(&b, c.admin, &err) == BC_NEEDS_ADMIN;
            c.admin = true;
            c.log[0] = '\0';
            ok = ok && bc_turn_off(&b, c.admin, &err) == BC_OK && strcmp(c.log, cases[i].off_log) == 0;
            ok = ok && bc_turn_off(&b, c.admin, &err) == BC_OK && strcmp(c.log, cases[i].off_log) == 0;
        }
        if (!ok) {
            fprintf(stderr, "smc case '%s' failed, log: %s\n", cases[i].name, c.log);
            failures++;
        }
    }
}

static void test_smc_failures(void) {
    chip stuck = CHIP(MANAGED_KEYS), odd = CHIP({"bfF0", 1, {2}}, {"bfD0", 4, {0, 0, 0, 60}}, {"bfE0", 4, {0}});
    bc_smc smc = {&stuck, chip_read, chip_write};
    bc_backend b = bc_smc_backend(&smc);
    bc_state state;
    bc_error err;

    stuck.stuck = "bfE0";
    CHECK(bc_set_limit(&b, 60, true, &err) == BC_FAILED);
    CHECK(b.get(b.ctx, &state, &err) && !state.enabled);

    /* Unfamiliar bytes must not turn into a made-up limit. */
    smc.ctx = &odd;
    CHECK(!b.get(b.ctx, &state, &err));
    CHECK(bc_set_limit(&b, 60, true, &err) == BC_FAILED && odd.log[0] == '\0');
}

static void test_smc_check(void) {
    chip intel = CHIP({"BCLM", 1, {77}}), toggles = CHIP({"CHTE", 4, {0}}), empty = CHIP({0});
    bc_smc smc = {&intel, chip_read, chip_write};
    bc_backend b = bc_smc_backend(&smc);
    char text[512] = "";
    FILE *out = fmemopen(text, sizeof text, "w");

    CHECK(b.check(b.ctx, out));
    fflush(out);
    CHECK(strstr(text, "found: BCLM\n") != NULL && strstr(text, "ok  limit reads as 77%") != NULL);
    smc.ctx = &toggles;
    CHECK(!b.check(b.ctx, out));
    smc.ctx = &empty;
    CHECK(!b.check(b.ctx, out));
    fclose(out);
    CHECK(strstr(text, "found: CHTE\n  no  the charging chip needs a background") != NULL);
    CHECK(strstr(text, "found: none\n") != NULL);
    CHECK(intel.log[0] == '\0' && toggles.log[0] == '\0');
}

static void test_find_backend(void) {
    fake builtin = {0}, no_builtin = {.unsupported = true};
    chip intel = CHIP({"BCLM", 1, {100}}), toggles = CHIP({"CH0B", 1, {0}}), tahoe = CHIP({"CHTE", 4, {0}});
    chip placeholder = CHIP({"BCLM", 0, {0}}, {"CHWA", 0, {0}}, {"bfF0", 0, {0}});
    bc_smc smc = {&intel, chip_read, chip_write};
    bc_backend first = backend_for(&builtin), missing = backend_for(&no_builtin), second = bc_smc_backend(&smc);
    const bc_backend *const both[] = {&first, &second}, *const old[] = {&missing, &second};
    bc_error err;

    CHECK(bc_find_backend(both, 2, &err) == &first);
    CHECK(bc_find_backend(old, 2, &err) == &second);
    smc.ctx = &toggles;
    CHECK(bc_find_backend(old, 2, &err) == NULL && strstr(err.text, "unsupported\n") && strstr(err.text, "background"));
    smc.ctx = &tahoe;
    CHECK(bc_find_backend(old, 2, &err) == NULL && strstr(err.text, "background") != NULL);
    smc.ctx = &placeholder;
    CHECK(bc_find_backend(old, 2, &err) == NULL && strstr(err.text, "no limit") != NULL);
}

static void test_describe(void) {
    static const struct {
        bc_battery battery;
        bc_state state;
        bc_active active;
        int active_limit;
        const char *want;
    } cases[] = {
        {{95, true, false}, {false, 100}, BC_ACTIVE_NO, 0, "off, charges to 100%"},
        {{95, false, false}, {true, 80}, BC_ACTIVE_YES, 80, "80%, applies when you plug in"},
        {{95, true, false}, {true, 80}, BC_ACTIVE_YES, 80, "80%, on, the battery is above it and won't charge"},
        {{80, true, false}, {true, 80}, BC_ACTIVE_YES, 80, "80%, on, holding there"},
        {{77, true, false}, {true, 80}, BC_ACTIVE_YES, 80, "80%, on, battery is below it"},
        {{80, true, true}, {true, 80}, BC_ACTIVE_YES, 80, "80%, on, charging will stop there"},
        {{50, true, true}, {true, 80}, BC_ACTIVE_YES, 80, "80%, on, charging will stop there"},
        {{90, true, true}, {true, 80}, BC_ACTIVE_YES, 80, "80%, on, but macOS is charging past it"},
        {{95, true, false}, {true, 60}, BC_ACTIVE_YES, 80, "60%, set, macOS can take a few minutes"},
        {{95, true, false}, {true, 60}, BC_ACTIVE_NO, 0, "60%, set, macOS can take a few minutes"},
        {{95, true, false}, {true, 60}, BC_ACTIVE_UNKNOWN, 0, "60%, set, but battcap can't tell"},
    };
    char text[128];
    for (size_t i = 0; i < sizeof cases / sizeof *cases; i++) {
        bc_describe_limit(&cases[i].battery, &cases[i].state, cases[i].active, cases[i].active_limit, text, sizeof text);
        if (strncmp(text, cases[i].want, strlen(cases[i].want)) != 0) {
            fprintf(stderr, "describe case %zu: %s\n", i, text);
            failures++;
        }
    }
}

int main(void) {
    test_describe();
    test_smc_generations();
    test_smc_failures();
    test_smc_check();
    test_find_backend();
    test_parse_limit();
    test_preset_needs_no_admin();
    test_change_while_enabled();
    test_exact();
    test_first_exact_limit_is_reset();
    test_refusals_write_nothing();
    test_unchanged_writes_nothing();
    test_failures_are_reported();
    test_off();
    test_parse_battlimit();
    if (failures != 0) return EXIT_FAILURE;
    puts("all tests passed");
    return EXIT_SUCCESS;
}

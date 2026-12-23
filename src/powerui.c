/*
 * Apple's built-in charge limit (System Settings > Battery).
 *
 * There is no public API for it. The private PowerUI framework has a client
 * that talks to the PowerUIAgent system service, and its presets work without
 * admin access. Its setter does not go below 80%, so other levels are written
 * to the service's own settings as root, followed by a reload notification.
 *
 * Every method signature is checked before the first call, so a macOS update
 * that changes one gives an error and not a wrong call.
 */
#include "backend.h"
#include "battlimit.h"
#include "mac.h"

#include <CoreFoundation/CoreFoundation.h>
#include <dlfcn.h>
#include <notify.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define POWERUI "/System/Library/PrivateFrameworks/PowerUI.framework/PowerUI"
#define SETTINGS CFSTR("com.apple.smartcharging.topoffprotection")
#define SETTINGS_CHANGED "com.apple.smartcharging.defaultschanged"

/* The only macOS release whose settings format has been checked. */
#define EXACT_MACOS_MAJOR 27

typedef CFErrorRef *error_out;

typedef struct {
    const char *name;
    const char *types; /* type encoding without the stack offsets */
} method;

static const method INIT = {"initWithClientName:", "@@:@"};
static const method SUPPORTED = {"isMCLSupported", "B@:"};
static const method ENABLED = {"isMCLCurrentlyEnabled:", "Q@:^@"};
static const method GET_LIMIT = {"getMCLLimitWithError:", "C@:^@"};
static const method SET_LIMIT = {"setMCLLimit:error:", "B@:C^@"};
static const method PRESETS = {"availableChargeLimitsWithError:", "@@:^@"};
static const method ENABLE = {"enableMCL:", "B@:^@"};
static const method DISABLE = {"disableMCL:", "B@:^@"};

static const method *const METHODS[] = {&INIT,      &SUPPORTED, &ENABLED, &GET_LIMIT,
                                        &SET_LIMIT, &PRESETS,   &ENABLE,  &DISABLE};
#define METHOD_COUNT (sizeof METHODS / sizeof *METHODS)

/* Lives until the process exits. */
static id client;

static Class find_class(void) {
    return dlopen(POWERUI, RTLD_LAZY) == NULL ? NULL : (Class)objc_getClass("PowerUISmartChargeClient");
}

/* NULL if the method is gone. */
static const char *find_types(Class class, method m) {
    Method found = class_getInstanceMethod(class, sel_registerName(m.name));
    return found == NULL ? NULL : method_getTypeEncoding(found);
}

static bool has_method(Class class, method m) {
    const char *types = find_types(class, m);
    if (types == NULL) return false;
    const char *want = m.types;
    for (; *types != '\0'; types++) {
        if (*types >= '0' && *types <= '9') continue;
        if (*types != *want) return false;
        want++;
    }
    return *want == '\0';
}

/* The built-in limit came with macOS 26.4, so before that it was never there. */
static bool fail_missing(bc_error *err) {
    bc_mac mac = bc_this_mac();
    if (!mac.apple_silicon || mac.major < 26 || (mac.major == 26 && mac.minor < 4)) {
        return bc_fail(err, "Apple's built-in charge limit needs macOS 26.4 or later on Apple silicon");
    }
#if !defined(__arm64__)
    return bc_fail(err, "battcap was built for Intel, build it again with `arch -arm64 make -B`");
#else
    return bc_fail(err,
                   "macOS %s changed the part that battcap uses to set the limit, "
                   "but you can still set one in System Settings > Battery",
                   mac.macos);
#endif
}

static bool connect_client(bc_error *err) {
    if (client != NULL) return true;
    Class class = find_class();
    if (class == NULL) return fail_missing(err);
    for (size_t i = 0; i < METHOD_COUNT; i++) {
        if (!has_method(class, *METHODS[i])) return fail_missing(err);
    }
    id object = ((id(*)(Class, SEL))objc_msgSend)(class, sel_registerName("alloc"));
    client = ((id(*)(id, SEL, CFStringRef))objc_msgSend)(object, sel_registerName(INIT.name), CFSTR("battcap"));
    if (client == NULL) return bc_fail(err, "could not connect to the macOS charge limit service");
    return true;
}

static bool fail_with(bc_error *err, const char *action, CFErrorRef cause) {
    char reason[160] = "no reason given";
    CFStringRef text = cause == NULL ? NULL : CFErrorCopyDescription(cause);
    if (text != NULL) {
        if (!CFStringGetCString(text, reason, sizeof reason, kCFStringEncodingUTF8)) {
            snprintf(reason, sizeof reason, "error %ld", (long)CFErrorGetCode(cause));
        }
        CFRelease(text);
    }
    return bc_fail(err, "macOS could not %s: %s", action, reason);
}

static bool powerui_probe(void *ctx, bc_error *err) {
    (void)ctx;
    if (!connect_client(err)) return false;
    if (!((BOOL(*)(id, SEL))objc_msgSend)(client, sel_registerName(SUPPORTED.name))) {
        return bc_fail(err, "macOS does not offer a charge limit on this Mac");
    }
    return true;
}

/* The levels in System Settings, as one bit for each percent. */
typedef struct {
    bool has[101];
} levels;

static bool read_presets(levels *presets, bc_error *err) {
    CFErrorRef cause = NULL;
    *presets = (levels){0};
    CFArrayRef list = ((CFArrayRef(*)(id, SEL, error_out))objc_msgSend)(client, sel_registerName(PRESETS.name), &cause);
    if (list == NULL || cause != NULL) return fail_with(err, "list its charge limits", cause);
    for (CFIndex i = 0; i < CFArrayGetCount(list); i++) {
        CFTypeRef item = CFArrayGetValueAtIndex(list, i);
        int value;
        if (CFGetTypeID(item) != CFNumberGetTypeID() || !CFNumberGetValue(item, kCFNumberIntType, &value) ||
            value < 0 || value > 100) {
            return bc_fail(err, "macOS listed its charge limits in an unknown format");
        }
        presets->has[value] = true;
    }
    return true;
}

static bool has_exact(void) {
    return bc_this_mac().major == EXACT_MACOS_MAJOR;
}

static bc_access powerui_access(void *ctx, int limit, bc_error *err) {
    levels presets;
    (void)ctx;
    if (limit == 100) return BC_ACCESS_FREE;
    if (!read_presets(&presets, err)) return BC_ACCESS_NONE;
    if (presets.has[limit]) return BC_ACCESS_FREE;
    if (has_exact()) return BC_ACCESS_ADMIN;
    bc_fail(err, "on macOS %s battcap can only set the levels in System Settings, not %d%%", bc_this_mac().macos,
            limit);
    return BC_ACCESS_NONE;
}

static bool powerui_get(void *ctx, bc_state *state, bc_error *err) {
    (void)ctx;
    CFErrorRef cause = NULL;
    unsigned long long enabled =
        ((unsigned long long (*)(id, SEL, error_out))objc_msgSend)(client, sel_registerName(ENABLED.name), &cause);
    if (cause != NULL) return fail_with(err, "read the charge limit state", cause);
    unsigned char limit =
        ((unsigned char (*)(id, SEL, error_out))objc_msgSend)(client, sel_registerName(GET_LIMIT.name), &cause);
    if (cause != NULL) return fail_with(err, "read the charge limit", cause);
    state->enabled = enabled != 0;
    state->limit = limit;
    return true;
}

static bc_active powerui_active(void *ctx, int *limit) {
    (void)ctx;
    char output[16384];
    FILE *pipe = popen("LC_ALL=C /usr/bin/pmset -g battlimit 2>/dev/null", "r");
    if (pipe == NULL) return BC_ACTIVE_UNKNOWN;
    size_t length = fread(output, 1, sizeof output - 1, pipe);
    output[length] = '\0';
    if (pclose(pipe) != 0) return BC_ACTIVE_UNKNOWN;
    return bc_parse_battlimit(output, limit);
}

static bool call(method m, const char *action, bc_error *err) {
    CFErrorRef cause = NULL;
    BOOL ok = ((BOOL(*)(id, SEL, error_out))objc_msgSend)(client, sel_registerName(m.name), &cause);
    return (ok && cause == NULL) || fail_with(err, action, cause);
}

static bool powerui_enable(void *ctx, bc_error *err) {
    (void)ctx;
    return call(ENABLE, "turn on the charge limit", err);
}

static bool powerui_disable(void *ctx, bc_error *err) {
    (void)ctx;
    return call(DISABLE, "turn off the charge limit", err);
}

static bool set_preset(int limit, bc_error *err) {
    CFErrorRef cause = NULL;
    BOOL ok = ((BOOL(*)(id, SEL, unsigned char, error_out))objc_msgSend)(client, sel_registerName(SET_LIMIT.name),
                                                                        (unsigned char)limit, &cause);
    return (ok && cause == NULL) || fail_with(err, "set the charge limit", cause);
}

static void write_setting(CFStringRef key, int value) {
    CFNumberRef number = CFNumberCreate(NULL, kCFNumberIntType, &value);
    CFPreferencesSetValue(key, number, SETTINGS, kCFPreferencesCurrentUser, kCFPreferencesAnyHost);
    CFRelease(number);
}

static bool set_exact(int limit, bc_error *err) {
    /* PowerUIAgent runs as root, so as any other user this silently does nothing. */
    if (geteuid() != 0) return bc_fail(err, "a limit of %d%% needs admin access", limit);
    write_setting(CFSTR("MCLFeatureState"), 1);
    write_setting(CFSTR("mclLimitValue"), limit);
    if (!CFPreferencesSynchronize(SETTINGS, kCFPreferencesCurrentUser, kCFPreferencesAnyHost)) {
        return bc_fail(err, "could not save the charge limit settings");
    }
    if (notify_post(SETTINGS_CHANGED) != NOTIFY_STATUS_OK) {
        return bc_fail(err, "saved the charge limit, but could not tell macOS to reload it");
    }
    return true;
}

static bool powerui_set(void *ctx, int limit, bc_error *err) {
    levels presets;
    (void)ctx;
    if (!read_presets(&presets, err)) return false;
    return presets.has[limit] ? set_preset(limit, err) : set_exact(limit, err);
}

static bool powerui_check(void *ctx, FILE *out) {
    levels presets;
    bc_state state;
    bc_error err;
    int limit = 0;
    size_t good = 0;

    fputs("\nApple's built-in limit\n", out);
    Class class = find_class();
    if (class == NULL) {
        fputs("  no  PowerUI charge limit client\n", out);
        return false;
    }
    fputs("  ok  PowerUI charge limit client\n", out);
    for (size_t i = 0; i < METHOD_COUNT; i++) {
        const char *types = find_types(class, *METHODS[i]);
        if (has_method(class, *METHODS[i])) {
            good++;
        } else {
            fprintf(out, "  no  %s is %s, expected %s\n", METHODS[i]->name, types == NULL ? "gone" : types,
                    METHODS[i]->types);
        }
    }
    fprintf(out, "  %s  %zu of %zu methods as expected\n", good == METHOD_COUNT ? "ok" : "no", good, METHOD_COUNT);
    if (good != METHOD_COUNT) return false;

    if (!powerui_probe(ctx, &err) || !read_presets(&presets, &err) || !powerui_get(ctx, &state, &err)) {
        fprintf(out, "  no  %s\n", err.text);
        return false;
    }
    fputs("  ok  levels without a password:", out);
    for (int i = 0; i < 100; i++) {
        if (presets.has[i]) fprintf(out, " %d", i);
    }
    fputs(has_exact() ? "\n  ok  other levels, with a password\n"
                      : "\n  --  other levels, which battcap can't set on this macOS version\n",
          out);
    if (state.enabled) {
        fprintf(out, "  ok  limit reads as %d%%\n", state.limit);
    } else {
        fputs("  ok  limit reads as off\n", out);
    }
    switch (powerui_active(ctx, &limit)) {
    case BC_ACTIVE_YES:
        fprintf(out, "  ok  macOS is applying %d%%\n", limit);
        return true;
    case BC_ACTIVE_NO:
        fputs("  ok  macOS is applying no limit right now\n", out);
        return true;
    default:
        fputs("  no  can't tell which limit macOS is applying\n", out);
        return false;
    }
}

const bc_backend *bc_powerui_backend(void) {
    static const bc_backend backend = {
        .probe = powerui_probe,
        .check = powerui_check,
        .access = powerui_access,
        .get = powerui_get,
        .active = powerui_active,
        .enable = powerui_enable,
        .disable = powerui_disable,
        .set = powerui_set,
    };
    return &backend;
}

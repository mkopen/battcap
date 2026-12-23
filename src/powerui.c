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

#include <CoreFoundation/CoreFoundation.h>
#include <dlfcn.h>
#include <notify.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/sysctl.h>
#include <unistd.h>

#define POWERUI "/System/Library/PrivateFrameworks/PowerUI.framework/PowerUI"
#define SETTINGS CFSTR("com.apple.smartcharging.topoffprotection")
#define SETTINGS_CHANGED "com.apple.smartcharging.defaultschanged"

/* The only macOS release whose settings format has been checked. */
#define EXACT_MACOS_MAJOR 27

#define NOT_BUILT_IN \
    "this macOS version has no built-in charge limit that battcap knows, " \
    "that needs macOS 26.4 or later on Apple silicon"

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

/* Lives until the process exits. */
static id client;

static bool has_method(Class class, method m) {
    Method found = class_getInstanceMethod(class, sel_registerName(m.name));
    const char *types = found == NULL ? NULL : method_getTypeEncoding(found);
    if (types == NULL) return false;
    const char *want = m.types;
    for (; *types != '\0'; types++) {
        if (*types >= '0' && *types <= '9') continue;
        if (*types != *want) return false;
        want++;
    }
    return *want == '\0';
}

static bool connect_client(bc_error *err) {
    static const method *const all[] = {&INIT,    &SUPPORTED, &ENABLED, &GET_LIMIT,
                                        &SET_LIMIT, &PRESETS, &ENABLE,  &DISABLE};
    if (client != NULL) return true;
    if (dlopen(POWERUI, RTLD_LAZY) == NULL) return bc_fail(err, NOT_BUILT_IN);
    Class class = (Class)objc_getClass("PowerUISmartChargeClient");
    if (class == NULL) return bc_fail(err, "macOS no longer provides its charge limit client");
    for (size_t i = 0; i < sizeof all / sizeof *all; i++) {
        if (!has_method(class, *all[i])) return bc_fail(err, NOT_BUILT_IN);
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

/* Whether `limit` is one of the levels in System Settings. */
static bool is_preset(int limit, bool *preset, bc_error *err) {
    CFErrorRef cause = NULL;
    *preset = false;
    CFArrayRef list = ((CFArrayRef(*)(id, SEL, error_out))objc_msgSend)(client, sel_registerName(PRESETS.name), &cause);
    if (list == NULL || cause != NULL) return fail_with(err, "list its charge limits", cause);
    for (CFIndex i = 0; i < CFArrayGetCount(list); i++) {
        CFTypeRef item = CFArrayGetValueAtIndex(list, i);
        int value;
        if (CFGetTypeID(item) != CFNumberGetTypeID() || !CFNumberGetValue(item, kCFNumberIntType, &value)) {
            return bc_fail(err, "macOS listed its charge limits in an unknown format");
        }
        if (value == limit) *preset = true;
    }
    return true;
}

static bool has_exact(void) {
    char version[32] = "";
    size_t size = sizeof version;
    if (sysctlbyname("kern.osproductversion", version, &size, NULL, 0) != 0) return false;
    return atoi(version) == EXACT_MACOS_MAJOR;
}

static bc_access powerui_access(void *ctx, int limit, bc_error *err) {
    bool preset = false;
    (void)ctx;
    if (limit == 100) return BC_ACCESS_FREE;
    if (!is_preset(limit, &preset, err)) return BC_ACCESS_NONE;
    if (preset) return BC_ACCESS_FREE;
    if (has_exact()) return BC_ACCESS_ADMIN;
    bc_fail(err, "this macOS version cannot set %d%%, only the levels in System Settings", limit);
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
    bool preset = false;
    (void)ctx;
    if (!is_preset(limit, &preset, err)) return false;
    return preset ? set_preset(limit, err) : set_exact(limit, err);
}

const bc_backend *bc_powerui_backend(void) {
    static const bc_backend backend = {
        .probe = powerui_probe,
        .access = powerui_access,
        .get = powerui_get,
        .active = powerui_active,
        .enable = powerui_enable,
        .disable = powerui_disable,
        .set = powerui_set,
    };
    return &backend;
}

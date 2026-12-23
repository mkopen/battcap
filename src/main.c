#include "battery.h"
#include "describe.h"
#include "limit.h"
#include "mac.h"
#include "smc.h"

#include <mach-o/dyld.h>
#include <pwd.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/param.h>
#include <unistd.h>

#define VERSION "0.4.0"
#define ISSUES "https://github.com/mkopen/battcap/issues"

enum { EXIT_USAGE = 2 };

static const char USAGE[] =
    "battcap stops your MacBook from charging past a level you choose.\n"
    "\n"
    "  battcap          Show the battery and the limit\n"
    "  battcap 80       Stop charging at 80%\n"
    "  battcap off      Remove the limit\n"
    "  battcap check    See if battcap still works after a macOS update\n"
    "  battcap help     Show this help\n"
    "  battcap version  Show the version\n"
    "\n"
    "On macOS 27 you can pick any level from 10 to 99. Other Macs offer fewer,\n"
    "and battcap tells you if yours can't do one. It asks for your password when\n"
    "macOS needs it.\n";

/*
 * sudo keeps the caller's HOME on macOS. Point it at root's own home before
 * any framework loads, so settings go where the root service reads them.
 */
static bool use_root_home(void) {
    if (geteuid() != 0) return true;
    struct passwd *root = getpwuid(0);
    return root != NULL && setenv("HOME", root->pw_dir, 1) == 0 && unsetenv("CFFIXED_USER_HOME") == 0;
}

void bc_pause(unsigned milliseconds) {
    usleep(milliseconds * 1000);
}

static int fail(const char *message) {
    fprintf(stderr, "battcap: %s\n", message);
    return EXIT_FAILURE;
}

static int show_status(const bc_backend *b) {
    bc_battery battery;
    bc_state state;
    bc_error err;
    char text[128];
    int active_limit = 0;

    if (!bc_read_battery(&battery)) return fail("this Mac has no battery");
    bc_describe_battery(&battery, text, sizeof text);
    printf("Battery  %s\n", text);

    if (!b->get(b->ctx, &state, &err)) return fail(err.text);
    bc_active active = state.enabled ? b->active(b->ctx, &active_limit) : BC_ACTIVE_NO;
    bc_describe_limit(&battery, &state, active, active_limit, text, sizeof text);
    printf("Limit    %s\n", text);
    return EXIT_SUCCESS;
}

/* Runs the same command again through sudo, which asks for the password. */
static int ask_for_admin(int limit) {
    char path[MAXPATHLEN], resolved[MAXPATHLEN], level[16];
    uint32_t size = sizeof path;

    snprintf(level, sizeof level, "%d", limit);
    if (!isatty(STDIN_FILENO)) {
        return fail("this needs admin access, run it with sudo");
    }
    if (_NSGetExecutablePath(path, &size) != 0 || realpath(path, resolved) == NULL) {
        return fail("could not find its own program file, run it with sudo");
    }
    if (limit == 100) {
        puts("macOS needs your password to remove the limit.");
    } else {
        printf("macOS needs your password to set %d%%.\n", limit);
    }
    fflush(stdout);
    execl("/usr/bin/sudo", "sudo", "--", resolved, level, (char *)NULL);
    return fail("could not start sudo");
}

/* A limit of 100 means no limit. */
static int set_limit(const bc_backend *b, int limit) {
    bc_error err;
    bool admin = geteuid() == 0;
    bc_result changed = limit == 100 ? bc_turn_off(b, admin, &err) : bc_set_limit(b, limit, admin, &err);
    if (changed == BC_NEEDS_ADMIN) return ask_for_admin(limit);
    if (changed == BC_FAILED) return fail(err.text);
    int result = show_status(b);
    if (limit != 100 && b->note != NULL) puts(b->note);
    return result;
}

/* Read-only. The output is meant to be posted in public. */
static int check(const bc_backend *const *all, size_t count) {
    bc_mac mac = bc_this_mac();
    bc_error err;
    bool ok = false;

    printf("battcap %s on %s (%s), macOS %s (%s)\n", VERSION, mac.model, mac.apple_silicon ? "Apple silicon" : "Intel",
           mac.macos, mac.build);
    const bc_backend *used = bc_find_backend(all, count, &err);
    for (size_t i = 0; i < count; i++) {
        bool good = all[i]->check(all[i]->ctx, stdout);
        if (all[i] == used) {
            ok = good;
            break;
        }
    }
    if (ok) {
        puts("\nEverything battcap needs on this Mac is there.");
        return EXIT_SUCCESS;
    }
    if (used == NULL) printf("\nbattcap can't limit charging on this Mac:\n%s\n", err.text);
    puts("\nIf the README lists this Mac as working, please report this with everything above:\n" ISSUES);
    return EXIT_FAILURE;
}

typedef enum { STATUS, SET, CHECK } action;

/* `limit` is only read for SET. */
static int run(action what, int limit) {
    bc_backend smc = bc_smc_backend(bc_smc_hardware());
    const bc_backend *const all[] = {bc_powerui_backend(), &smc};
    const size_t count = sizeof all / sizeof *all;
    bc_battery battery;
    bc_error err;

    if (!bc_read_battery(&battery)) return fail("this Mac has no battery");
    if (what == CHECK) return check(all, count);
    const bc_backend *b = bc_find_backend(all, count, &err);
    if (b == NULL) {
        fprintf(stderr, "battcap can't limit charging on this Mac:\n%s\nRun `battcap check` for details.\n", err.text);
        return EXIT_FAILURE;
    }
    return what == SET ? set_limit(b, limit) : show_status(b);
}

int main(int argc, char **argv) {
    int limit;

    if (!use_root_home()) return fail("could not find root's home folder");
    /* `battcap set 80` reads naturally too. */
    if (argc == 3 && strcmp(argv[1], "set") == 0) {
        argv++;
        argc--;
    }
    const char *command = argc == 1 ? "status" : argc == 2 ? argv[1] : "";

    if (bc_parse_limit(command, &limit)) return run(SET, limit);
    if (strcmp(command, "off") == 0) return run(SET, 100);
    if (strcmp(command, "status") == 0) return run(STATUS, 0);
    if (strcmp(command, "check") == 0) return run(CHECK, 0);
    if (strcmp(command, "version") == 0 || strcmp(command, "--version") == 0) {
        puts("battcap " VERSION);
        return EXIT_SUCCESS;
    }
    if (strcmp(command, "help") == 0 || strcmp(command, "--help") == 0 || strcmp(command, "-h") == 0) {
        fputs(USAGE, stdout);
        return EXIT_SUCCESS;
    }
    fputs("battcap: use a level from 10 to 99, like `battcap 80`, or `battcap off`.\n"
          "Run `battcap help` to see everything it can do.\n",
          stderr);
    return EXIT_USAGE;
}

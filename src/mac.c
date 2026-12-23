#include "mac.h"

#include <stdio.h>
#include <string.h>
#include <sys/sysctl.h>

static void read_text(const char *name, char *text, size_t size) {
    if (sysctlbyname(name, text, &size, NULL, 0) != 0) strcpy(text, "unknown");
}

bc_mac bc_this_mac(void) {
    bc_mac mac = {0};
    int arm64 = 0;
    size_t size = sizeof arm64;
    read_text("hw.model", mac.model, sizeof mac.model);
    read_text("kern.osproductversion", mac.macos, sizeof mac.macos);
    read_text("kern.osversion", mac.build, sizeof mac.build);
    sscanf(mac.macos, "%d.%d", &mac.major, &mac.minor);
    mac.apple_silicon = sysctlbyname("hw.optional.arm64", &arm64, &size, NULL, 0) == 0 && arm64 == 1;
    return mac;
}

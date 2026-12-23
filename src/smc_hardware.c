/* Talks to the AppleSMC driver. */
#include "smc.h"

#include <IOKit/IOKitLib.h>
#include <string.h>
#include <unistd.h>

/* The request layout and numbers below are fixed by the driver. */
enum { SMC_CALL = 2, SMC_READ = 5, SMC_WRITE = 6, SMC_KEY_INFO = 9 };

typedef struct {
    uint32_t key;
    uint8_t version[8];
    uint8_t power_limits[16];
    struct {
        uint32_t size;
        uint32_t type;
        uint32_t attributes;
    } info;
    uint8_t result;
    uint8_t status;
    uint8_t command;
    uint32_t index;
    uint8_t bytes[32];
} request;

_Static_assert(sizeof(request) == 80, "the AppleSMC driver expects 80 bytes");

static bool call(io_connect_t connection, request *r) {
    request reply = {0};
    size_t size = sizeof reply;
    if (IOConnectCallStructMethod(connection, SMC_CALL, r, sizeof *r, &reply, &size) != KERN_SUCCESS) return false;
    if (size != sizeof reply || reply.result != 0) return false;
    *r = reply;
    return true;
}

static io_connect_t connect_smc(void) {
    static io_connect_t connection;
    if (connection == 0) {
        io_service_t service = IOServiceGetMatchingService(0, IOServiceMatching("AppleSMC"));
        if (service == 0) return 0;
        if (IOServiceOpen(service, mach_task_self(), 0, &connection) != KERN_SUCCESS) connection = 0;
        IOObjectRelease(service);
    }
    return connection;
}

/* Settings a Mac lacks can still be listed with a size of 0. */
static bool prepare(const char *key, size_t size, uint8_t command, request *r) {
    uint32_t code = (uint32_t)key[0] << 24 | (uint32_t)key[1] << 16 | (uint32_t)key[2] << 8 | (uint32_t)key[3];
    request info = {.key = code, .command = SMC_KEY_INFO};
    if (size == 0 || size > sizeof r->bytes || connect_smc() == 0) return false;
    if (!call(connect_smc(), &info) || info.info.size != size) return false;
    *r = (request){.key = code, .command = command, .info.size = (uint32_t)size};
    return true;
}

static bool hardware_read(void *ctx, const char *key, uint8_t *bytes, size_t size) {
    request r;
    (void)ctx;
    if (!prepare(key, size, SMC_READ, &r) || !call(connect_smc(), &r)) return false;
    memcpy(bytes, r.bytes, size);
    return true;
}

static bool hardware_write(void *ctx, const char *key, const uint8_t *bytes, size_t size) {
    request r;
    (void)ctx;
    if (geteuid() != 0 || !prepare(key, size, SMC_WRITE, &r)) return false;
    memcpy(r.bytes, bytes, size);
    return call(connect_smc(), &r);
}

const bc_smc *bc_smc_hardware(void) {
    static const bc_smc hardware = {
        .read = hardware_read,
        .write = hardware_write,
    };
    return &hardware;
}

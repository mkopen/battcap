#ifndef BATTCAP_SMC_H
#define BATTCAP_SMC_H

#include "backend.h"

#include <stdint.h>

/*
 * The SMC is the chip that runs charging. Its settings are named by four
 * letters. Tests replace this with a fake chip.
 */
typedef struct bc_smc {
    void *ctx;
    /* Both fail unless the setting exists and is exactly `size` bytes. */
    bool (*read)(void *ctx, const char *key, uint8_t *bytes, size_t size);
    bool (*write)(void *ctx, const char *key, const uint8_t *bytes, size_t size);
} bc_smc;

/* The real chip. */
const bc_smc *bc_smc_hardware(void);

/* Macs without Apple's built-in limit whose chip can hold one by itself. */
bc_backend bc_smc_backend(const bc_smc *smc);

#endif

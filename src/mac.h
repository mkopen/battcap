#ifndef BATTCAP_MAC_H
#define BATTCAP_MAC_H

#include <stdbool.h>

typedef struct {
    char model[32]; /* eg: Mac14,9 */
    char macos[32]; /* eg: 27.2.1 */
    char build[32];
    int major, minor;
    bool apple_silicon; /* the hardware, even when battcap was built for Intel */
} bc_mac;

bc_mac bc_this_mac(void);

#endif

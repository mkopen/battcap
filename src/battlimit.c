#include "battlimit.h"

#include <CoreFoundation/CoreFoundation.h>
#include <ctype.h>
#include <stdlib.h>
#include <string.h>

/* Every value in the list is text, even the numbers. */
static bool get_number(CFDictionaryRef row, CFStringRef key, long max, long *number) {
    char text[8], *end;
    CFTypeRef value = CFDictionaryGetValue(row, key);
    if (value == NULL || CFGetTypeID(value) != CFStringGetTypeID() ||
        !CFStringGetCString(value, text, sizeof text, kCFStringEncodingUTF8) || !isdigit((unsigned char)text[0])) {
        return false;
    }
    *number = strtol(text, &end, 10);
    return *end == '\0' && *number <= max;
}

static bc_active read_rows(CFArrayRef rows, int *limit) {
    bc_active result = BC_ACTIVE_NO;
    for (CFIndex i = 0; i < CFArrayGetCount(rows); i++) {
        long ended, level;
        CFDictionaryRef row = CFArrayGetValueAtIndex(rows, i);
        if (CFGetTypeID(row) != CFDictionaryGetTypeID()) return BC_ACTIVE_UNKNOWN;
        CFTypeRef reason = CFDictionaryGetValue(row, CFSTR("chargeSocLimitReason"));
        if (reason == NULL || !get_number(row, CFSTR("Terminated"), 1, &ended) ||
            !get_number(row, CFSTR("chargeSocLimitSoc"), 100, &level)) {
            return BC_ACTIVE_UNKNOWN;
        }
        /* Other macOS features register limits too; those are not the user's. */
        if (ended == 1 || !CFEqual(reason, CFSTR("manualChargeLimit"))) continue;
        if (result == BC_ACTIVE_YES && *limit != (int)level) return BC_ACTIVE_UNKNOWN;
        *limit = (int)level;
        result = BC_ACTIVE_YES;
    }
    return result;
}

bc_active bc_parse_battlimit(const char *output, int *limit) {
    static const char none[] = "No battery level limits set";
    static const char header[] = "Battery level limits:";
    bc_active result = BC_ACTIVE_UNKNOWN;

    if (strncmp(output, none, strlen(none)) == 0) return BC_ACTIVE_NO;
    if (strncmp(output, header, strlen(header)) != 0) return BC_ACTIVE_UNKNOWN;

    /* What follows the header is a property list in Apple's old text format. */
    const char *list = output + strlen(header);
    CFDataRef data = CFDataCreate(NULL, (const UInt8 *)list, (CFIndex)strlen(list));
    CFPropertyListRef rows = CFPropertyListCreateWithData(NULL, data, kCFPropertyListImmutable, NULL, NULL);
    if (rows != NULL) {
        if (CFGetTypeID(rows) == CFArrayGetTypeID()) result = read_rows(rows, limit);
        CFRelease(rows);
    }
    CFRelease(data);
    return result;
}

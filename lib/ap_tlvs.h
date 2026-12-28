/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef OPENDECO_AP_TLVS_H
#define OPENDECO_AP_TLVS_H

#include <stddef.h>
#include <stdint.h>

#define OD1905_AP_MAX_RADIOS 2
#define OD1905_AP_MAX_BSS 4
#define OD1905_AP_MAX_STATIONS 64

struct od1905_ap_station {
    uint8_t mac[6];
    uint32_t age_seconds;
};

struct od1905_ap_bss {
    uint8_t bssid[6];
    uint8_t ssid_len;
    uint8_t ssid[32];
    uint8_t station_count;
    struct od1905_ap_station stations[OD1905_AP_MAX_STATIONS];
};

struct od1905_ap_radio {
    uint8_t uid[6];
    uint8_t bss_count;
    struct od1905_ap_bss bss[OD1905_AP_MAX_BSS];
};

struct od1905_ap_inventory {
    uint8_t radio_count;
    struct od1905_ap_radio radios[OD1905_AP_MAX_RADIOS];
};

/* Insert 131 and, when stations exist, 132 before the EOM of a type-3
 * response built by the base encoder. Return new length or -1. Inputs must
 * be a single fresh AP snapshot; this function does no device I/O. */
int od1905_append_ap_tlvs(uint8_t *frame, size_t length, size_t capacity,
                          const struct od1905_ap_inventory *aps);

#endif

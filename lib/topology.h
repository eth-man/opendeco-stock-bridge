/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef OPENDECO_TOPOLOGY_H
#define OPENDECO_TOPOLOGY_H

#include <stddef.h>
#include <stdbool.h>
#include <stdint.h>

#define OD1905_MAX_FRAME 1514
#define OD1905_MAX_INTERFACES 16
#define OD1905_MAX_BRIDGES 16

struct od1905_interface {
    uint8_t mac[6];
    uint16_t media_type;
    uint8_t media_info[10];
    uint8_t media_info_len;
};

struct od1905_bridge {
    uint8_t count;
    uint8_t members[OD1905_MAX_INTERFACES][6];
};

struct od1905_inventory {
    uint8_t al[6];
    uint8_t ingress[6];
    uint8_t interface_count;
    struct od1905_interface interfaces[OD1905_MAX_INTERFACES];
    uint8_t bridge_count;
    struct od1905_bridge bridges[OD1905_MAX_BRIDGES];
    bool parent_neighbor;
    uint8_t parent_al[6];
    uint8_t neighbor_interface[6];
    uint8_t neighbor_bridge;
};

/* Return encoded length or -1. No sockets, file reads or global IDs.
 * The caller owns a fresh inventory and must not alias out with query. */
int od1905_discovery(uint8_t *out, size_t capacity,
                     const struct od1905_inventory *inventory, uint16_t mid);
int od1905_reply(uint8_t *out, size_t capacity,
                 const struct od1905_inventory *inventory,
                 const uint8_t expected_peer[6],
                 const uint8_t *query, size_t query_length);

#endif

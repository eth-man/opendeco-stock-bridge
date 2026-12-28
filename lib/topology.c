/* SPDX-License-Identifier: GPL-2.0-only */
/* Bounded base IEEE 1905 discovery/topology encoder from an explicit inventory. */
#include "topology.h"

#include <stdbool.h>
#include <string.h>

static const uint8_t group[6] = {0x01, 0x80, 0xc2, 0x00, 0x00, 0x13};

struct output {
    uint8_t *bytes;
    size_t used;
    size_t capacity;
};

static bool append(struct output *out, const void *bytes, size_t count)
{
    if (count > out->capacity - out->used) return false;
    memcpy(out->bytes + out->used, bytes, count);
    out->used += count;
    return true;
}

static bool byte(struct output *out, uint8_t value)
{
    return append(out, &value, 1);
}

static bool be16(struct output *out, uint16_t value)
{
    uint8_t b[2] = {(uint8_t)(value >> 8), (uint8_t)value};
    return append(out, b, 2);
}

static uint16_t read16(const uint8_t *b)
{
    return (uint16_t)((unsigned)b[0] << 8 | b[1]);
}

static bool unicast(const uint8_t mac[6])
{
    static const uint8_t zero[6] = {0};
    return !(mac[0] & 1) && memcmp(mac, zero, 6);
}

static bool valid_inventory(const struct od1905_inventory *in)
{
    if (!in || !unicast(in->al) || !unicast(in->ingress) ||
        !in->interface_count || in->interface_count > OD1905_MAX_INTERFACES ||
        in->bridge_count > OD1905_MAX_BRIDGES) return false;
    bool ingress_found = false;
    for (unsigned i = 0; i < in->interface_count; i++) {
        const struct od1905_interface *iface = &in->interfaces[i];
        if (!unicast(iface->mac) || iface->media_info_len > sizeof(iface->media_info)) return false;
        if (!memcmp(iface->mac, in->ingress, 6)) ingress_found = true;
        for (unsigned j = 0; j < i; j++)
            if (!memcmp(iface->mac, in->interfaces[j].mac, 6)) return false;
    }
    if (!ingress_found) return false;
    if (in->parent_neighbor) {
        if (!unicast(in->parent_al) || !unicast(in->neighbor_interface) ||
            !memcmp(in->parent_al, in->al, 6) || in->neighbor_bridge > 1) return false;
        bool local_found = false;
        for (unsigned i = 0; i < in->interface_count; i++)
            if (!memcmp(in->neighbor_interface, in->interfaces[i].mac, 6)) local_found = true;
        if (!local_found) return false;
    }
    bool used[OD1905_MAX_INTERFACES] = {0};
    for (unsigned i = 0; i < in->bridge_count; i++) {
        const struct od1905_bridge *bridge = &in->bridges[i];
        if (bridge->count < 2 || bridge->count > in->interface_count) return false;
        for (unsigned j = 0; j < bridge->count; j++) {
            unsigned k = 0;
            for (; k < in->interface_count; k++)
                if (!memcmp(bridge->members[j], in->interfaces[k].mac, 6)) break;
            if (k == in->interface_count || used[k]) return false;
            used[k] = true;
        }
    }
    return true;
}

static bool header(struct output *out, const uint8_t destination[6],
                   const uint8_t source[6], uint16_t type, uint16_t mid)
{
    const uint8_t prefix[4] = {0x89, 0x3a, 0, 0};
    return append(out, destination, 6) && append(out, source, 6) &&
           append(out, prefix, sizeof(prefix)) && be16(out, type) &&
           be16(out, mid) && byte(out, 0) && byte(out, 0x80);
}

static bool tlv_start(struct output *out, uint8_t type, uint16_t length)
{
    return byte(out, type) && be16(out, length);
}

int od1905_discovery(uint8_t *out, size_t capacity,
                     const struct od1905_inventory *inventory, uint16_t mid)
{
    if (!out || capacity > OD1905_MAX_FRAME) capacity = OD1905_MAX_FRAME;
    if (!out || !valid_inventory(inventory)) return -1;
    struct output b = {.bytes = out, .capacity = capacity};
    if (!header(&b, group, inventory->al, 0, mid) ||
        !tlv_start(&b, 1, 6) || !append(&b, inventory->al, 6) ||
        !tlv_start(&b, 2, 6) || !append(&b, inventory->ingress, 6) ||
        !tlv_start(&b, 0, 0)) return -1;
    return (int)b.used;
}

static bool query_ok(const uint8_t *query, size_t size,
                     const struct od1905_inventory *in, const uint8_t peer[6])
{
    if (!query || !unicast(peer) || size < 25 || size > OD1905_MAX_FRAME ||
        memcmp(query + 6, peer, 6) ||
        (memcmp(query, in->al, 6) && memcmp(query, in->ingress, 6)) ||
        memcmp(query + 12, "\x89\x3a\x00\x00\x00\x02", 6) ||
        query[20] || query[21] != 0x80) return false;
    size_t at = 22;
    bool profile = false;
    while (size - at >= 3) {
        uint8_t kind = query[at];
        uint16_t length = read16(query + at + 1);
        at += 3;
        if (length > size - at) return false;
        if (kind == 0) {
            if (length) return false;
            for (; at < size; at++) if (query[at]) return false;
            return true;
        }
        if (kind != 0xb3 || length != 1 || profile ||
            query[at] < 1 || query[at] > 3) return false;
        profile = true;
        at += length;
    }
    return false;
}

int od1905_reply(uint8_t *out, size_t capacity,
                 const struct od1905_inventory *inventory,
                 const uint8_t expected_peer[6],
                 const uint8_t *query, size_t query_length)
{
    if (!out || capacity > OD1905_MAX_FRAME) capacity = OD1905_MAX_FRAME;
    if (!out || !expected_peer || !valid_inventory(inventory) ||
        (inventory->parent_neighbor && memcmp(inventory->parent_al, expected_peer, 6)) ||
        !query_ok(query, query_length, inventory, expected_peer)) return -1;
    if ((uintptr_t)out < (uintptr_t)query + query_length &&
        (uintptr_t)query < (uintptr_t)out + capacity) return -1;
    struct output b = {.bytes = out, .capacity = capacity};
    if (!header(&b, expected_peer, inventory->al, 3, read16(query + 18))) return -1;
    unsigned device_length = 7;
    for (unsigned i = 0; i < inventory->interface_count; i++)
        device_length += 9 + inventory->interfaces[i].media_info_len;
    if (!tlv_start(&b, 3, (uint16_t)device_length) ||
        !append(&b, inventory->al, 6) || !byte(&b, inventory->interface_count)) return -1;
    for (unsigned i = 0; i < inventory->interface_count; i++) {
        const struct od1905_interface *iface = &inventory->interfaces[i];
        if (!append(&b, iface->mac, 6) || !be16(&b, iface->media_type) ||
            !byte(&b, iface->media_info_len) ||
            !append(&b, iface->media_info, iface->media_info_len)) return -1;
    }
    unsigned bridge_length = 1;
    for (unsigned i = 0; i < inventory->bridge_count; i++)
        bridge_length += 1 + 6 * inventory->bridges[i].count;
    if (!tlv_start(&b, 4, (uint16_t)bridge_length) ||
        !byte(&b, inventory->bridge_count)) return -1;
    for (unsigned i = 0; i < inventory->bridge_count; i++) {
        const struct od1905_bridge *bridge = &inventory->bridges[i];
        if (!byte(&b, bridge->count)) return -1;
        for (unsigned j = 0; j < bridge->count; j++)
            if (!append(&b, bridge->members[j], 6)) return -1;
    }
    if (inventory->parent_neighbor &&
        (!tlv_start(&b, 7, 13) ||
         !append(&b, inventory->neighbor_interface, 6) ||
         !append(&b, inventory->parent_al, 6) ||
         !byte(&b, inventory->neighbor_bridge))) return -1;
    if (!tlv_start(&b, 0, 0)) return -1;
    return (int)b.used;
}

/* SPDX-License-Identifier: GPL-2.0-only */
#include "topology.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

static struct od1905_inventory synthetic(void)
{
    struct od1905_inventory in = {0};
    uint8_t al[6] = {0x02, 0, 0, 0, 0, 1};
    uint8_t ethernet[6] = {0x02, 0, 0, 0, 0, 2};
    uint8_t ap[6] = {0x02, 0, 0, 0, 0, 3};
    memcpy(in.al, al, 6);
    memcpy(in.ingress, ethernet, 6);
    in.interface_count = 2;
    memcpy(in.interfaces[0].mac, ethernet, 6);
    in.interfaces[0].media_type = 1;
    memcpy(in.interfaces[1].mac, ap, 6);
    in.interfaces[1].media_type = 0x0108;
    in.bridge_count = 1;
    in.bridges[0].count = 2;
    memcpy(in.bridges[0].members[0], ethernet, 6);
    memcpy(in.bridges[0].members[1], ap, 6);
    return in;
}

int main(void)
{
    uint8_t discovery[OD1905_MAX_FRAME];
    uint8_t reply[OD1905_MAX_FRAME];
    uint8_t query[32] = {0};
    uint8_t peer[6] = {0x02, 0, 0, 0, 0, 4};
    struct od1905_inventory in = synthetic();
    int n = od1905_discovery(discovery, sizeof(discovery), &in, 0x1234);
    assert(n == 43 && !memcmp(discovery + 6, in.al, 6));
    assert(!memcmp(discovery, "\x01\x80\xc2\x00\x00\x13", 6));
    assert(discovery[17] == 0 && discovery[18] == 0x12 && discovery[19] == 0x34);
    memcpy(query, in.ingress, 6);
    memcpy(query + 6, peer, 6);
    memcpy(query + 12, "\x89\x3a\x00\x00\x00\x02", 6);
    query[18] = 0xab;
    query[19] = 0xcd;
    query[21] = 0x80;
    n = od1905_reply(reply, sizeof(reply), &in, peer, query, 25);
    assert(n == 70 && !memcmp(reply, peer, 6) && !memcmp(reply + 6, in.al, 6));
    assert(reply[17] == 3 && reply[18] == 0xab && reply[19] == 0xcd);
    assert(reply[22] == 3 && reply[25] == 0x02 && reply[31] == 2);
    assert(reply[50] == 4 && reply[53] == 1);
    assert(od1905_reply(reply, (size_t)n - 1, &in, peer, query, 25) == -1);
    assert(od1905_reply(reply, sizeof(reply), &in, NULL, query, 25) == -1);
    assert(od1905_reply(query, sizeof(query), &in, peer, query, 25) == -1);
    query[21] = 0x81;
    assert(od1905_reply(reply, sizeof(reply), &in, peer, query, 25) == -1);
    query[21] = 0x80;
    query[20] = 1;
    assert(od1905_reply(reply, sizeof(reply), &in, peer, query, 25) == -1);
    query[20] = 0;
    assert(od1905_reply(reply, sizeof(reply), &in, peer, query, 24) == -1);
    assert(od1905_discovery(discovery, 42, &in, 0x1234) == -1);
    query[22] = 0xb3;
    query[24] = 1;
    query[25] = 2;
    assert(od1905_reply(reply, sizeof(reply), &in, peer, query, 29) == n);
    query[25] = 4;
    assert(od1905_reply(reply, sizeof(reply), &in, peer, query, 29) == -1);
    query[25] = 2;
    query[6] ^= 1;
    assert(od1905_reply(reply, sizeof(reply), &in, peer, query, 29) == -1);
    query[6] ^= 1;
    in.parent_neighbor = true;
    memcpy(in.parent_al, peer, 6);
    memcpy(in.neighbor_interface, in.ingress, 6);
    n = od1905_reply(reply, sizeof(reply), &in, peer, query, 29);
    assert(n == 86 && reply[67] == 7 && reply[69] == 13);
    in.parent_al[5] ^= 1;
    assert(od1905_reply(reply, sizeof(reply), &in, peer, query, 29) == -1);
    in.parent_neighbor = false;
    in.interface_count = 17;
    assert(od1905_reply(reply, sizeof(reply), &in, peer, query, 29) == -1);
    in.interface_count = 2;
    in.bridges[0].members[1][5] = 7;
    assert(od1905_reply(reply, sizeof(reply), &in, peer, query, 29) == -1);
    printf("PASS synthetic 1905 discovery/topology encoding and bounded query rejection\n");
}

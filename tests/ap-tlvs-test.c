/* SPDX-License-Identifier: GPL-2.0-only */
#include "ap_tlvs.h"
#include "topology.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

static int find(const uint8_t *frame, int length, unsigned kind)
{
    for (int at = 22; at + 3 <= length;) {
        int type = frame[at], count = frame[at + 1] << 8 | frame[at + 2];
        if (type == (int)kind) return at;
        if (type == 0 || at + 3 + count > length) return -1;
        at += 3 + count;
    }
    return -1;
}

int main(void)
{
    struct od1905_inventory in = {0};
    const uint8_t own[6] = {2, 0, 0, 0, 0, 1};
    const uint8_t ingress[6] = {2, 0, 0, 0, 0, 2};
    const uint8_t peer[6] = {2, 0, 0, 0, 0, 3};
    uint8_t query[25] = {0}, frame[1514], saved[1514];
    memcpy(in.al, own, 6);
    memcpy(in.ingress, ingress, 6);
    in.interface_count = 1;
    memcpy(in.interfaces[0].mac, ingress, 6);
    in.interfaces[0].media_type = 1;
    memcpy(query, ingress, 6);
    memcpy(query + 6, peer, 6);
    memcpy(query + 12, "\x89\x3a\x00\x00\x00\x02", 6);
    query[18] = 0x12;
    query[19] = 0x34;
    query[21] = 0x80;
    int base = od1905_reply(frame, sizeof(frame), &in, peer, query, sizeof(query));
    assert(base > 0);

    struct od1905_ap_inventory aps = {0};
    aps.radio_count = 2;
    for (int i = 0; i < 2; i++) {
        struct od1905_ap_radio *radio = &aps.radios[i];
        radio->uid[0] = 2;
        radio->uid[5] = (uint8_t)(10 + i);
        radio->bss_count = 1;
        radio->bss[0].bssid[0] = 2;
        radio->bss[0].bssid[5] = (uint8_t)(20 + i);
        radio->bss[0].ssid_len = 4;
        memcpy(radio->bss[0].ssid, "demo", 4);
    }
    struct od1905_ap_bss *ap = &aps.radios[1].bss[0];
    ap->station_count = 1;
    ap->stations[0].mac[0] = 2;
    ap->stations[0].mac[5] = 30;
    ap->stations[0].age_seconds = 70000;
    int full = od1905_append_ap_tlvs(frame, base, sizeof(frame), &aps);
    assert(full == base + 3 + 1 + 2 * (7 + 7 + 4) + 3 + 1 + 8 + 8);
    int bss = find(frame, full, 131), clients = find(frame, full, 132);
    assert(bss == base - 3 && clients > bss);
    assert(frame[bss + 3] == 2 && frame[clients + 3] == 1);
    assert(frame[clients + 18] == 255 && frame[clients + 19] == 255);
    assert(frame[full - 3] == 0 && frame[full - 2] == 0 && frame[full - 1] == 0);

    memcpy(saved, frame, sizeof(frame));
    assert(od1905_append_ap_tlvs(frame, full, sizeof(frame), &aps) == -1);
    assert(!memcmp(frame, saved, sizeof(frame)));
    assert(od1905_append_ap_tlvs(frame, base, (size_t)full - 1, &aps) == -1);
    assert(!memcmp(frame, saved, sizeof(frame)));

    base = od1905_reply(frame, sizeof(frame), &in, peer, query, sizeof(query));
    ap->station_count = 0;
    full = od1905_append_ap_tlvs(frame, base, sizeof(frame), &aps);
    assert(full > base && find(frame, full, 132) == -1);
    assert(find(frame, full, 131) == base - 3);

    base = od1905_reply(frame, sizeof(frame), &in, peer, query, sizeof(query));
    memcpy(aps.radios[1].bss[0].bssid, aps.radios[0].bss[0].bssid, 6);
    assert(od1905_append_ap_tlvs(frame, base, sizeof(frame), &aps) == -1);
    aps.radios[1].bss[0].bssid[5] = 21;
    aps.radios[0].bss[0].station_count = 1;
    aps.radios[1].bss[0].station_count = 1;
    aps.radios[0].bss[0].stations[0].mac[0] = 2;
    aps.radios[0].bss[0].stations[0].mac[5] = 30;
    assert(od1905_append_ap_tlvs(frame, base, sizeof(frame), &aps) == -1);
    puts("PASS current AP/client TLV encoding, empty refresh and invalid snapshots");
}

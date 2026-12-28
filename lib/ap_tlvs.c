/* SPDX-License-Identifier: GPL-2.0-only */
#include "ap_tlvs.h"

#include <stdbool.h>
#include <string.h>

#define FRAME_MAX 1514

static bool unicast(const uint8_t mac[6])
{
    static const uint8_t zero[6];
    return !(mac[0] & 1) && memcmp(mac, zero, 6);
}

static bool base_ok(const uint8_t *frame, size_t length)
{
    if (!frame || length < 25 || length > FRAME_MAX ||
        memcmp(frame + 12, "\x89\x3a\x00\x00\x00\x03", 6) ||
        frame[20] || frame[21] != 0x80) return false;
    unsigned step = 0;
    size_t at = 22;
    while (length - at >= 3) {
        unsigned kind = frame[at];
        unsigned n = (unsigned)frame[at + 1] << 8 | frame[at + 2];
        at += 3;
        if (n > length - at) return false;
        if (kind == 0) return !n && at == length && step >= 2;
        if (step == 0 && kind == 3 && n >= 7) step = 1;
        else if (step == 1 && kind == 4 && n >= 1) step = 2;
        else if (step == 2 && kind == 7 && n == 13) step = 3;
        else return false;
        at += n;
    }
    return false;
}

static bool valid_aps(const struct od1905_ap_inventory *aps,
                      size_t *n131, size_t *n132)
{
    if (!aps || !aps->radio_count || aps->radio_count > OD1905_AP_MAX_RADIOS)
        return false;
    size_t bss131 = 1, bss132 = 1;
    unsigned active = 0;
    for (unsigned r = 0; r < aps->radio_count; r++) {
        const struct od1905_ap_radio *radio = &aps->radios[r];
        if (!unicast(radio->uid) || !radio->bss_count ||
            radio->bss_count > OD1905_AP_MAX_BSS) return false;
        for (unsigned prior = 0; prior < r; prior++)
            if (!memcmp(radio->uid, aps->radios[prior].uid, 6)) return false;
        bss131 += 7;
        for (unsigned b = 0; b < radio->bss_count; b++) {
            const struct od1905_ap_bss *ap = &radio->bss[b];
            if (!unicast(ap->bssid) || ap->ssid_len > sizeof(ap->ssid) ||
                ap->station_count > OD1905_AP_MAX_STATIONS) return false;
            bss131 += 7 + ap->ssid_len;
            if (ap->station_count) {
                active++;
                bss132 += 8 + 8 * ap->station_count;
            }
            for (unsigned s = 0; s < ap->station_count; s++) {
                if (!unicast(ap->stations[s].mac)) return false;
                for (unsigned prior = 0; prior < s; prior++)
                    if (!memcmp(ap->stations[s].mac,
                                ap->stations[prior].mac, 6)) return false;
                for (unsigned pr = 0; pr <= r; pr++) {
                    const struct od1905_ap_radio *earlier = &aps->radios[pr];
                    unsigned stop = pr == r ? b : earlier->bss_count;
                    for (unsigned pb = 0; pb < stop; pb++)
                        for (unsigned ps = 0; ps < earlier->bss[pb].station_count; ps++)
                            if (!memcmp(ap->stations[s].mac,
                                        earlier->bss[pb].stations[ps].mac, 6))
                                return false;
                }
            }
            for (unsigned pr = 0; pr <= r; pr++) {
                const struct od1905_ap_radio *earlier = &aps->radios[pr];
                unsigned stop = pr == r ? b : earlier->bss_count;
                for (unsigned pb = 0; pb < stop; pb++)
                    if (!memcmp(ap->bssid, earlier->bss[pb].bssid, 6))
                        return false;
            }
        }
    }
    if (active > 255 || bss131 > 65535 || bss132 > 65535) return false;
    *n131 = bss131;
    *n132 = active ? bss132 : 0;
    return true;
}

static void put16(uint8_t *out, uint16_t value)
{
    out[0] = (uint8_t)(value >> 8);
    out[1] = (uint8_t)value;
}

int od1905_append_ap_tlvs(uint8_t *frame, size_t length, size_t capacity,
                          const struct od1905_ap_inventory *aps)
{
    size_t n131 = 0, n132 = 0;
    if (capacity > FRAME_MAX) capacity = FRAME_MAX;
    if (length > capacity || !base_ok(frame, length) ||
        !valid_aps(aps, &n131, &n132)) return -1;
    size_t result = length + 3 + n131 + (n132 ? 3 + n132 : 0);
    if (result > capacity) return -1;
    size_t at = length - 3;
    frame[at++] = 131;
    put16(frame + at, (uint16_t)n131);
    at += 2;
    frame[at++] = aps->radio_count;
    for (unsigned r = 0; r < aps->radio_count; r++) {
        const struct od1905_ap_radio *radio = &aps->radios[r];
        memcpy(frame + at, radio->uid, 6);
        at += 6;
        frame[at++] = radio->bss_count;
        for (unsigned b = 0; b < radio->bss_count; b++) {
            const struct od1905_ap_bss *ap = &radio->bss[b];
            memcpy(frame + at, ap->bssid, 6);
            at += 6;
            frame[at++] = ap->ssid_len;
            memcpy(frame + at, ap->ssid, ap->ssid_len);
            at += ap->ssid_len;
        }
    }
    if (n132) {
        frame[at++] = 132;
        put16(frame + at, (uint16_t)n132);
        at += 2;
        unsigned active = 0;
        for (unsigned r = 0; r < aps->radio_count; r++)
            for (unsigned b = 0; b < aps->radios[r].bss_count; b++)
                active += !!aps->radios[r].bss[b].station_count;
        frame[at++] = (uint8_t)active;
        for (unsigned r = 0; r < aps->radio_count; r++) {
            const struct od1905_ap_radio *radio = &aps->radios[r];
            for (unsigned b = 0; b < radio->bss_count; b++) {
                const struct od1905_ap_bss *ap = &radio->bss[b];
                if (!ap->station_count) continue;
                memcpy(frame + at, ap->bssid, 6);
                at += 6;
                put16(frame + at, ap->station_count);
                at += 2;
                for (unsigned s = 0; s < ap->station_count; s++) {
                    const struct od1905_ap_station *station = &ap->stations[s];
                    memcpy(frame + at, station->mac, 6);
                    at += 6;
                    put16(frame + at, (uint16_t)(station->age_seconds > 65535 ?
                                                65535 : station->age_seconds));
                    at += 2;
                }
            }
        }
    }
    frame[at++] = 0;
    frame[at++] = 0;
    frame[at++] = 0;
    return at == result ? (int)at : -1;
}

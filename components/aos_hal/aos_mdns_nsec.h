/*
 * AmoledOS - "this name has an IPv4 address and nothing else", in mDNS.
 *
 * Whoever opens http://charlie.local asks for the name's A and AAAA records
 * at once. The watch has IPv6 off (docs/RAM-AUDIT.md) and espressif/mdns
 * simply does not mention the second one, so macOS and iOS wait for it until
 * they give up: five seconds per lookup. RFC 6762, section 6.1, has the
 * answer for that: an NSEC record that lists the types the name does have.
 *
 * Works on the finished packet, in the place where the component sends it
 * (__wrap_mdns_priv_if_write in aos_hal_esp32.c), since the component is a
 * downloaded one. Plain C, tested on the Mac: tools/nsec_harness.c.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define AOS_NSEC_LEN 17         /* what it adds to a packet */

static inline unsigned aos_nsec_u16(const uint8_t *p) { return (unsigned)p[0] << 8 | p[1]; }

/* Past the name at 'at', or 0 if it runs out of the packet. */
static inline size_t aos_nsec_skip_name(const uint8_t *d, size_t len, size_t at)
{
    while (at < len) {
        if (d[at] == 0)           return at + 1;
        if ((d[at] & 0xC0) != 0)  return at + 2;    /* a pointer ends it */
        at += 1u + d[at];
    }
    return 0;
}

/* Adds the record to a response that carries a live A record and no AAAA.
 * 'cap' is the room in 'd'. Returns the new length, the same if there was
 * nothing to add. */
static inline size_t aos_nsec_add(uint8_t *d, size_t len, size_t cap)
{
    if (len < 12 || len + AOS_NSEC_LEN > cap || !(d[2] & 0x80)) {
        return len;
    }
    size_t at = 12, name = 0;
    uint8_t ttl[4] = { 0 };
    for (unsigned q = aos_nsec_u16(d + 4); q; q--) {
        at = aos_nsec_skip_name(d, len, at);
        if (!at || (at += 4) > len) return len;
    }
    unsigned records = aos_nsec_u16(d + 6) + aos_nsec_u16(d + 8) + aos_nsec_u16(d + 10);
    for (; records; records--) {
        size_t here = at;
        at = aos_nsec_skip_name(d, len, at);
        if (!at || at + 10 > len) return len;
        unsigned type = aos_nsec_u16(d + at);
        if (type == 28 || type == 47) return len;   /* AAAA, NSEC */
        if (type == 1 && !name && (d[at + 4] | d[at + 5] | d[at + 6] | d[at + 7])) {
            name = here;                            /* TTL 0 is a goodbye */
            for (int i = 0; i < 4; i++) ttl[i] = d[at + 4 + i];
        }
        at += 10u + aos_nsec_u16(d + at + 8);
        if (at > len) return len;
    }
    if (!name || name > 0x3FFF || at != len) {
        return len;
    }
    /* A name that is itself a pointer is copied: a pointer to a pointer is
     * legal, but not everybody follows it. */
    uint8_t p0 = (d[name] & 0xC0) ? d[name] : (uint8_t)(0xC0 | name >> 8);
    uint8_t p1 = (d[name] & 0xC0) ? d[name + 1] : (uint8_t)name;
    const uint8_t rec[AOS_NSEC_LEN] = {
        p0, p1, 0, 47, 0x80, 1, ttl[0], ttl[1], ttl[2], ttl[3],
        0, 5, p0, p1, 0, 1, 0x40,       /* next name: itself; block 0, one byte: A */
    };
    for (int i = 0; i < AOS_NSEC_LEN; i++) d[len + i] = rec[i];
    unsigned extra = aos_nsec_u16(d + 10) + 1;
    d[10] = (uint8_t)(extra >> 8);
    d[11] = (uint8_t)extra;
    return len + AOS_NSEC_LEN;
}

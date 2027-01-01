// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// Synthetic AML for a zero-speed UART ResourceTemplate. No firmware required.
#include "../../platform/acpi/SamAcpi.h"
#include <assert.h>
#include <string.h>

static unsigned char device[] =
    "\x5b\x82\x40\x00" "SSH_"
    "\x08_HID\x0d" "MSHW0084\0"
    "\x08SULS\0"
    "\x08SUBR\x0c\x00\x09\x3d\x00"
    "\x08SBUF\x11\x25\x0a\x22"
    "\x8e\x1d\0\x02\0\x03\x02\x35\0\x01\x0a\0"
    "\0\0\0\0\x40\0\x20\0\0\xc0" "\\_SB.UR23\0" "\x79\0"
    "\x8aSBUF\x0a\x0c" "BAUD"
    "\x14\x23_INI\0"
        "\xa0\x10\x93SULS\0\x70SUBRBAUD"
        "\xa1\x0b\x70\x0c\x00\x09\x3d\x00" "BAUD"
    "\x14\x0b_CRS\0\xa4SBUF";

static unsigned char *find(const char *key)
{
    for (unsigned i = 0; i + strlen(key) < sizeof(device); ++i)
        if (M61Eq(device + i, sizeof(device) - i, key)) return device + i;
    assert(0);
    return NULL;
}

static unsigned parse(unsigned n, M61Serial *s)
{
    memset(s, 0, sizeof(*s));
    unsigned f = M61_DSDT | M61_CONTROLLER | M61_MEMORY | M61_IRQ | M61Scan(device, n, s);
    return M61Validate(f, s, 1);
}

int main(void)
{
    M61Serial s, copy;
    const unsigned n = sizeof(device) - 1;
    device[2] |= (n - 2) & 15;
    device[3] = (n - 2) >> 4;
    unsigned flags = parse(n, &s);
    assert(flags == 0x1df && M61_ALLOWED(flags));
    assert(!s.raw && s.subr == M61_RATE && s.proof == M61_PROVEN && !s.reject && M61Source(&s) == 2);
    assert(s.format == 0xc0000035 && s.fifo == 0x00200040 && s.meta == 0x01020002);
    copy = s;
    assert(!M61_ALLOWED(M61Validate(flags, &copy, 0)) && (copy.reject & M61_HANDOFF));
    copy = s;
    assert(!M61_ALLOWED(M61Validate(flags ^ M61_RTSCTS, &copy, 1)));
    copy = s;
    copy.proof &= ~M61_FIELD;
    assert(!M61_ALLOWED(M61Validate(flags, &copy, 1)));
    copy = s;
    assert(!M61_ALLOWED(flags | M61Scan(device, n, &copy)) && (copy.reject & M61_MULTIPLE));
    for (unsigned i = 0; i < n; ++i) {
        assert(!M61_ALLOWED(parse(i, &s)));
        if (i < 8) continue;
        device[2] = 0x40 | ((i - 2) & 15);
        device[3] = (i - 2) >> 4;
        assert(!M61_ALLOWED(parse(i, &s)));
    }
    device[2] = 0x40 | ((n - 2) & 15);
    device[3] = (n - 2) >> 4;
    unsigned char *r = find("\x8e\x1d");
    unsigned char *mutations[] = {
        find("\x08SUBR") + 6, find("\x8aSBUF") + 6, find("\x8aSBUF") + 7,
        find("\x8aSBUF"), find("_INI"), find("SUBRBAUD") + 4, find("\xa1\x0b") + 4,
        find("_CRS"), find("\xa4SBUF") + 1, find("\x08SBUF") + 8,
        r + 12, r + 8, r + 20, r + 30,
    };
    for (unsigned i = 0; i < sizeof(mutations) / sizeof(*mutations); ++i) {
        *mutations[i] ^= 1;
        assert(!M61_ALLOWED(parse(n, &s)));
        *mutations[i] ^= 1;
    }
    r[7] = 0x36;
    assert(parse(n, &s) == 0x1eb && s.reject == M61_BAD_FLOW);
    r[7] = 0x34;
    assert(parse(n, &s) == 0x1cf && !s.reject);
    r[13] = 9;
    r[14] = 0x3d;
    assert(parse(n, &s) == 0x1cf && M61Source(&s) == 1 && !s.proof);
    return 0;
}

// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// Connect the loader's own AML recognition to iasl output or a minimal test DeviceOp.
#include "../../platform/acpi/SamAcpi.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static unsigned scan(unsigned char *data, unsigned size)
{
    M61Serial serial = {0};
    return M61_DSDT | M61Scan(data, size, &serial);
}

int main(int argc, char **argv)
{
    unsigned char data[4096] = {
        0x5b, 0x82, 17, 'U', 'R', '2', '3',
        0x86, 9, 0, 1, 0, 0x80, 0x89, 0, 0, 0x40, 0, 0,
        0x5b, 0x82, 47, 'S', 'S', 'H', '_', 13, 'M', 'S', 'H', 'W', '0', '0', '8', '4', 0,
        0x8e, 29, 0, 2, 0, 3, 2, 0x34, 0, 1, 10, 0, 0, 9, 0x3d, 0,
        32, 0, 32, 0, 0, 0, 92, '_', 'S', 'B', '.', 'U', 'R', '2', '3', 0
    };
    unsigned size = 68;
    if (argc == 2) {
        FILE *file = fopen(argv[1], "rb");
        assert(file);
        size = fread(data, 1, sizeof(data), file);
        fclose(file);
        assert(size > 36 && size < sizeof(data) && !memcmp(data, "SSDT", 4));
        assert(scan(data + 36, size - 36) == (M61_REQUIRED | M61_IRQ));
    }
    assert(M61_ALLOWED(scan(data, size)));
    unsigned char *uart = memchr(data, 0x8e, size);
    assert(uart && uart + 32 <= data + size);
    for (unsigned i = 0; i < (unsigned)(uart + 32 - data); ++i)
        assert(!M61_ALLOWED(scan(data, i)));
    uart[7] = 0x35;
    assert(scan(data, size) & M61_RTSCTS);
    uart[7] = 0x36;
    assert(!M61_ALLOWED(scan(data, size)));
    uart[7] = 0x34;
    for (unsigned i = 0; i < 4; ++i) {
        uart[12 + i] ^= 1;
        assert(!M61_ALLOWED(scan(data, size)));
        uart[12 + i] ^= 1;
    }
    uart[30] = '4';
    assert(!M61_ALLOWED(scan(data, size)));
    uart[30] = '3';
    uart[1] = 0xff;
    assert(!M61_ALLOWED(scan(data, size)));
    uart[1] = 29;
    unsigned char *mem = memchr(data, 0x86, size);
    assert(mem && mem + 12 <= data + size);
    mem[5] ^= 1;
    assert(!M61_ALLOWED(scan(data, size)));
    return 0;
}

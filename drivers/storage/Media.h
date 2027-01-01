// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
#pragma once
// Only the measured T5 layout: 512-byte sectors, second partition starts at
// 16 MiB, exactly 512 MiB, FAT32 with two mirrors and 4 KiB clusters.
// The callback can read a single sector. There is deliberately no write path.
typedef int (*M5Read)(void *, unsigned, unsigned char *);
typedef unsigned char M5Byte;
typedef struct {
    M5Read read;
    void *ctx;
    unsigned fat, sectors, data, max;
    M5Byte block[512] __attribute__((aligned(4096)));
} M5Reader;

static unsigned m5le(const M5Byte *p)
{
    return p[0] | ((unsigned)p[1] << 8) | ((unsigned)p[2] << 16) | ((unsigned)p[3] << 24);
}

static unsigned m5crc(unsigned c, const M5Byte *p, unsigned n)
{
    while (n--) {
        c ^= *p++;
        for (int j = 0; j < 8; ++j) c = (c >> 1) ^ ((0u - (c & 1)) & 0xedb88320u);
    }
    return c;
}

static int m5equal(const M5Byte *a, const char *b, unsigned n)
{
    while (n--) if (*a++ != (M5Byte)*b++) return 0;
    return 1;
}

static int m5get(M5Reader *d, unsigned sector)
{
    return sector < 32768 + 1048576 && d->read(d->ctx, sector, d->block);
}

static unsigned m5next(M5Reader *d, unsigned cluster)
{
    if (cluster < 2 || cluster > d->max) return 0;
    unsigned sector = d->fat + cluster / 128;
    unsigned offset = (cluster % 128) * 4;
    if (!m5get(d, sector)) return 0;
    unsigned a = m5le(d->block + offset);
    if (!m5get(d, sector + d->sectors) || m5le(d->block + offset) != a) return 0;
    return a & 0x0fffffff;
}

static int m5_primary_header(M5Reader *d)
{
    M5Byte *b = d->block;
    if (!m5get(d,1) || !m5equal(b,"EFI PART",8) || m5le(b+8)!=65536 || m5le(b+12)!=92 ||
        m5le(b+24)!=1 || m5le(b+28)) return 0;
    const unsigned crc = m5le(b+16);
    b[16] = b[17] = b[18] = b[19] = 0;
    return ~m5crc(~0u, b, 92) == crc;
}

static int m5layout(M5Reader *d)
{
    M5Byte *b = d->block;
    if (!m5_primary_header(d) || m5le(b+72)!=2 || m5le(b+76) ||
        m5le(b+80)!=128 || m5le(b+84)!=128 || m5le(b+40)!=34 || m5le(b+44) ||
        m5le(b+52) || m5le(b+48)<32768+1048576-1) return 0;
    unsigned table = m5le(b+88), c = ~0u;
    for (unsigned i=0; i<32; ++i) {
        if (!m5get(d,2+i)) return 0;
        // Microsoft reserved partition followed by the removable ESP.
        if (!i && (!m5equal(b,"\x16\xe3\xc9\xe3\x5c\x0b\xb8\x4d\x81\x7d\xf9\x2d\xf0\x02\x15\xae",16) ||
            m5le(b+32)!=34 || m5le(b+36) || m5le(b+40)!=32767 || m5le(b+44) ||
            !m5equal(b+128,"\x28\x73\x2a\xc1\x1f\xf8\xd2\x11\xba\x4b\x00\xa0\xc9\x3e\xc9\x3b",16) ||
            m5le(b+160)!=32768 || m5le(b+164) ||
            m5le(b+168)!=32768+1048576-1 || m5le(b+172))) return 0;
        for (unsigned j=i?0:256; j<512; j+=128) {
            if (!m5equal(b+j, "\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0", 16) &&
                !m5le(b+j+36) && m5le(b+j+32)<32768+1048576) return 0;
        }
        c = m5crc(c,b,512);
    }
    if (~c != table || !m5get(d,32768) || b[510]!=85 || b[511]!=170 ||
        b[11] || b[12]!=2 || b[13]!=8 || b[16]!=2 || b[17] || b[18] ||
        b[19] || b[20] || b[22] || b[23] || m5le(b+28)!=32768 ||
        m5le(b+32)!=1048576 || m5le(b+44)!=2 || (b[40]&128)) return 0;
    unsigned reserved = b[14] | (unsigned)b[15]<<8;
    d->sectors = m5le(b+36);
    if (reserved<1 || !d->sectors || d->sectors>4096) return 0;
    d->fat = 32768 + reserved;
    d->data = d->fat + 2*d->sectors;
    d->max = (32768+1048576-d->data)/8 + 1;
    return d->max < d->sectors*128 && d->max >= 65526;
}

static inline int m5verify(M5Reader *d)
{
    if (!m5layout(d)) return 0;
    unsigned file = 0, root = 2, visited[16], dirs=0;
    // Bound directory walks on malformed media. Reject duplicate short names.
    for (unsigned step=0; step<16; ++step) {
        if (root < 2 || root > d->max) return 0;
        for (unsigned i=0; i<dirs; i++) if (visited[i]==root) return 0;
        visited[dirs++] = root;
        for (unsigned i=0; i<8; ++i) {
            if (!m5get(d,d->data+(root-2)*8+i)) return 0;
            for (unsigned j=0; j<512; j+=32) {
                const M5Byte *p = d->block+j;
                if (!*p) {
                    if (m5next(d,root)<0xffffff8) return 0;
                    goto found;
                }
                if (p[11]&0x18 || !m5equal(p,"M5CHECK BIN",11)) continue;
                if (file || m5le(p+28)!=8192) return 0;
                file = (m5le(p+20)<<16) | (m5le(p+26)&65535);
                if (file < 2 || file > d->max) return 0;
            }
        }
        root = m5next(d,root);
        if (root >= 0xffffff8) goto found;
    }
    return 0;
found:
    for (unsigned k=0; k<2; ++k) {
        if (file < 3 || file > d->max) return 0;
        for (unsigned i=0; i<dirs; i++) if (visited[i]==file) return 0;
        for (unsigned i=0; i<8; ++i) {
            if (!m5get(d,d->data+(file-2)*8+i)) return 0;
            for (unsigned j=0; j<512; ++j) {
                unsigned at = k*4096+i*512+j;
                if (d->block[j] != (M5Byte)(at*73 + (at>>8) + 37)) return 0;
            }
        }
        file = m5next(d,file);
    }
    return file >= 0xffffff8;
}

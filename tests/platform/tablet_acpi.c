// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// Synthetic DeviceOps exercise the same bounded tablet scan as the EFI loader.
#include "../../platform/acpi/SamAcpi.h"
#include "../../platform/acpi/TabletAcpi.h"
#include <assert.h>
#include <string.h>

static unsigned device(const char *id, const unsigned char *body, unsigned n, unsigned prior)
{
    unsigned char d[128] = {0x5b,0x82,0};
    assert(n <= 58);
    d[2] = n + 5;
    memcpy(d + 3, id, 4);
    memcpy(d + 7, body, n);
    for (unsigned i = 0; i < n + 7; ++i)
        assert(M6TabletScan(d, i, prior) == prior);
    return M6TabletScan(d, n + 7, prior);
}

static void put(unsigned char *p, unsigned n)
{
    for (unsigned i = 0; i < 4; ++i) p[i] = n >> (8 * i);
}

static void fabric(void)
{
    unsigned char ecam[60] = {0};
    put(ecam + 44, 0x80000000);
    put(ecam + 48, 7);
    ecam[52] = 4;
    ecam[55] = 1;
    assert(M6Ecam(ecam, sizeof(ecam)) && !M6Ecam(ecam, 59));
    M66Record r={0};
    assert(M6EcamTrace(ecam,sizeof(ecam),r.v) && r.v[M66_ecam]==0x780000000ULL);
    assert(r.v[M66_bus_last]==1 && r.v[M66_bus_first]==0 && r.v[M66_mcfg_count]==1);
    ecam[52] = 5;
    assert(!M6Ecam(ecam, sizeof(ecam)));
    unsigned char a[216] = {0};
    put(a + 36, 3);
    put(a + 40, 48);
    unsigned char *root = a + 48, *mmu = root + 56, *its = mmu + 88;
    *root = 2; root[1] = 56; put(root + 28, 4);
    put(root + 8, 1); put(root + 12, 36);
    put(root + 40, 0xffff); put(root + 44, 0x40000); put(root + 48, 104);
    *mmu = 4; mmu[1] = 88; put(mmu + 16, 0x15480000);
    put(mmu + 8, 1); put(mmu + 12, 68);
    put(mmu + 72, 0x7ffff); put(mmu + 76, 0x80000); put(mmu + 80, 192);
    its[1] = 24; put(its + 16, 1);
    assert(M6Iort(a,sizeof(a)) == 3);
    assert(M6IortTrace(a,sizeof(a),r.v)==3 && r.v[M66_iort_count]==3);
    assert(r.v[M66_iort_policy]==1);
    assert(M6IortTrace(a,sizeof(a),r.v)==3 && r.v[M66_iort_policy]==4);
    unsigned char extended[264]={0};
    memcpy(extended,a,sizeof(a));
    put(extended+36,4);
    unsigned char *rmr=extended+216;
    *rmr=6; rmr[1]=48; put(rmr+8,1); put(rmr+12,28);
    put(rmr+36,0x40100); put(rmr+40,104);
    M66Record check={0};
    assert(M6IortTrace(extended,sizeof(extended),check.v)==3 && check.v[M66_iort_policy]==2);
    *rmr=1;
    memset(&check,0,sizeof(check));
    assert(M6IortTrace(extended,sizeof(extended),check.v)==3 && check.v[M66_iort_policy]==3);
    assert(r.v[M66_smmu]==0x15480000 && r.v[M66_sid]==0x40100);
    assert(r.v[M66_sid_start]==0x40000 && r.v[M66_rid_count]==65536);
    for (unsigned i = 0; i < sizeof(a); ++i) assert(!M6Iort(a,i));
    put(mmu + 80, 104);
    assert(M6Iort(a,sizeof(a)) == 1);
    put(root + 12, 0xfffffff0);
    assert(!M6Iort(a,sizeof(a)));
}

int main(void)
{
    fabric();
    M61Serial s = {0};
    assert(!M61Scan(NULL, 0, &s));
    unsigned char bus[] = "QCOM0F10\0\x86\x09\0\x01\0\0\xa8\0\0\x40\0\0";
    unsigned char hid[] = "PNP0C50\0MSHW0784\0"
        "\x8e\x19\0\x02\0\x01\x02\0\0\x01\x06\0\x80\x1a\x06\0\x16\0\\_SB.I2C9";
    unsigned char bt[] = "QCOM0F6B\0"
        "\x8e\x1d\0\x01\0\x03\x02\x35\0\x01\x0a\0\0\xc2\x01\0\x20\0\x20\0\0\xc0\\_SB.UR15";
    unsigned base = device("I2C9",bus,sizeof(bus),0);
    assert(base == M6_I2C && !M6Has(base,M6_TOUCH));
    unsigned flags = device("ITCH",hid,sizeof(hid),base);
    assert(M6Has(flags,M6_TOUCH) && !M6Has(flags,M6_RADIO));
    flags = device("ITCH",hid,sizeof(hid),flags);
    assert(!M6Has(flags,M6_TOUCH) && M6Has(flags,M6_I2C));
    for (unsigned i = 17; i < sizeof(hid); ++i) {
        hid[i] ^= 1;
        assert(!M6Has(device("ITCH",hid,sizeof(hid),base),M6_TOUCH));
        hid[i] ^= 1;
    }
    assert(M6Has(device("BTH0",bt,sizeof(bt),M6_UART),M6_RADIO));
    bt[9 + 12] ^= 1;
    assert(!M6Has(device("BTH0",bt,sizeof(bt),M6_UART),M6_RADIO));
    bus[14] ^= 1;
    assert(!device("I2C9",bus,sizeof(bus),0));
    return 0;
}

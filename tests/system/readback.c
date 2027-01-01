// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <assert.h>
#include "../../drivers/storage/Media.h"
#include "../../drivers/usb/SurfaceUSB.h"

static unsigned transfers;
static int readblock(void *p, unsigned lba, unsigned char *block)
{
    assert(++transfers < 256);
    assert(lba < 32768+1048576);
    FILE *f = p;
    return fseek(f,512L*lba,SEEK_SET)==0 && fread(block,1,512,f)==512;
}

static void routes(void)
{
    // ID registers from the first Surface 2076 sample. The routes are
    // synthetic. The original 128-entry limit stopped before slot zero.
    unsigned g[1024] = {[8]=0x7c017eba, [9]=0x6000006f, [10]=0x5222};
    struct M5Report s = {.sid=0x1420, .connected=2};
    assert(!m5_scan(&s,g,0xc00+185*4));
    assert(m5_scan(&s,g,sizeof(g)) && s.groups==186 && s.freeSlots==186 && !m5_found(&s));
    g[512+185]=0x80001420;
    g[768+185]=110;
    assert(m5_scan(&s,g,sizeof(g)) && m5_found(&s) && s.slot==185 && s.s2cr==110);
    assert(!s.shared && s.valid==1 && s.freeSlot==0 && s.freeSlots==185);
    g[768+185]=111;
    assert(m5_scan(&s,g,sizeof(g)) && !m5_found(&s));
    g[768+185]=5;
    g[512+1]=0x80001460;
    g[768+1]=5;
    assert(m5_scan(&s,g,sizeof(g)) && m5_found(&s) && s.shared==1);
    g[512+1]=0x80401460;
    assert(m5_scan(&s,g,sizeof(g)) && s.matches==2 && !m5_found(&s));
    g[0]=8;
    assert(!m5_scan(&s,g,sizeof(g)));
    g[0]=0;
    g[8]=0x7c017e00;
    assert(!m5_scan(&s,g,sizeof(g)));
    g[8]=0x7c017eff;
    g[512+254]=0x80001420;
    assert(m5_scan(&s,g,sizeof(g)) && s.slot==254 && s.groups==255);
}

int main(int argc, char **argv)
{
    routes();
    if (argc!=2) return 2;
    struct M5Report state = {.cap=0x01000040};
    assert(m5_xhci(&state, 0x08001040,1,0x2000,0x1000,0x4000));
    assert(state.ports==8 && state.runtime==0x1000);
    assert(!m5_xhci(&state, 0x08001040,0,0x2000,0x1000,0x4000));
    assert(!m5_xhci(&state, 0x08001040,1,0xfffffff0,0x1000,0x4000));
    assert(!m5_xhci(&state, 0x08001040,1,0x2000,0x4000,0x4000));
    assert(!m5_xhci(&state, 0x00001040,1,0x2000,0x1000,0x4000));
    assert(m5_smr(0x1420,0x80001420) && !m5_smr(0x1420,0x80001460));
    assert(m5_smr(0x1420,0x801f1421) && !m5_smr(0x1420,0x00001420));
    assert(!m5_poll_ready(0,3,8) && !m5_poll_ready(1,2,0) && m5_poll_ready(1,3,0));
    FILE *fp=fopen(argv[1],"rb");
    if (!fp) return 2;
    M5Reader d={.read=readblock,.ctx=fp};
    int valid=m5verify(&d);
    fclose(fp);
    return valid?0:1;
}

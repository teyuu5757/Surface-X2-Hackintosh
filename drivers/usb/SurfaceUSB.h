// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
#pragma once
// All offsets are byte offsets into the one advertised host window.
#if defined(M5_PORT) && M5_PORT == 3
#define M5_REPORT_VERSION 6
enum { M5_USB_SAMPLES = 4 };
struct M5USBDevice {
    unsigned vendor, product, deviceClass, protocol, speed;
};
#elif defined(M5_PORT) && M5_PORT == 2
#define M5_REPORT_VERSION 4
#else
#define M5_REPORT_VERSION 3
#endif
#if defined(M5_PORT) && M5_PORT >= 2
// The sampler exposes two test transitions and
// the lifetime of their event driver, never a key code or report payload.
enum { M5_IDLE, M5_FIRST, M5_SECOND };
enum { M5_ATTACHED = 1, M5_STARTED = 3, M5_COMPLETE = 7 };
struct M5InputSample {
    unsigned long long driver, stamp;
    unsigned action;
};
struct M5InputTest {
    unsigned long long driver, stamp;
    unsigned progress;
};

static inline unsigned m5_input_step(struct M5InputTest *state, unsigned count,
                                     const struct M5InputSample *sample)
{
#if M5_PORT == 2
    const bool attached = count == 1;
#else
    const bool attached = count != 0;
#endif
    if (!attached || !sample->driver) {
        state->driver = state->stamp = state->progress = 0;
        return 0;
    }
    if (state->driver != sample->driver) {
        state->driver = sample->driver;
        state->stamp = 0;
        state->progress = M5_ATTACHED;
    }
    if (sample->stamp > state->stamp) {
        state->stamp = sample->stamp;
        if (state->progress == M5_ATTACHED && sample->action == M5_FIRST)
            state->progress = M5_STARTED;
        else if (state->progress == M5_STARTED && sample->action == M5_SECOND)
            state->progress = M5_COMPLETE;
    }
    return state->progress;
}
#endif
struct M5Report {
    unsigned version, stage, host, sid, cap, ports, connected, runtime;
    unsigned id0, id1, id2, matches, smr, s2cr, interrupts, devices;
    unsigned disks, disk, keyboards, pointers, block, errors;
    unsigned cr0, groups, valid, freeSlots, slot, freeSlot, shared;
    unsigned cmd, sts, hcs, hcc, page, portsc[2];
    unsigned bank, maps, rejects, fault;
    unsigned step, used, enabled, tables, faults, ctl;
    unsigned expected, observed, restored, liveCmd, liveSts, livePort;
    unsigned tcr2, liveRoute, syndrome;
    unsigned vmid, asid, liveCtl;
    unsigned links, wakes, resumed, interfaces, storage, scsi, blocks;
#if defined(M5_PORT) && M5_PORT >= 2
    struct M5InputSample key, motion;
#endif
#if defined(M5_PORT) && M5_PORT == 3
    unsigned hubs, hubPorts, hidInterfaces, livePort1;
    struct M5USBDevice usb[M5_USB_SAMPLES];
#endif
};

static inline bool m5_disk_ready(const struct M5Report *s)
{
    return s->version == M5_REPORT_VERSION && !s->errors && s->stage == 5 &&
           s->disks == 1 && s->disk <= 99 && s->block == 512 && s->interrupts &&
           !s->fault && !s->rejects;
}

static inline bool m5_xhci(struct M5Report *s, unsigned params1, unsigned hcc,
                           unsigned dboff, unsigned rtsoff, unsigned bytes)
{
    unsigned cap = s->cap & 255, ver = s->cap >> 16;
    unsigned slots = params1 & 255, irqs = (params1 >> 8) & 0x7ff;
    unsigned ports = params1 >> 24;
    // Refuse a controller that cannot address the high DRAM window.
    if (ver < 0x100 || ver > 0x120 || cap < 0x20 || (cap & 3) ||
        !slots || !irqs || !ports || ports > 32 || !(hcc & 1) ||
        (dboff & 3) || (rtsoff & 31) || bytes < 4096 ||
        cap + 0x400 + 16 * ports > bytes ||
        dboff < cap + 0x400 + 16 * ports || dboff > bytes - 4 * (slots + 1) ||
        rtsoff < cap + 0x400 + 16 * ports || rtsoff > bytes - 0x80)
        return false;
    s->ports = ports;
    s->runtime = rtsoff;
    return true;
}

static inline bool m5_smr(unsigned id, unsigned smr)
{
    unsigned ignore = (smr >> 16) & 0x7fff;
    return (smr >> 31) && !((smr ^ id) & 0x7fff & ~ignore);
}

// GR0 occupies one 4 KiB page. The two arrays each have space for 256
// words. NUMSMRG is an eight-bit count, independent of ID1.NUMCB.
// Check both ranges before touching the first entry. This reader only
// implements the standard 15-bit SMR format, never the EXID layout.
static inline bool m5_scan(struct M5Report *s, const volatile unsigned *gr0, unsigned bytes)
{
    if (!gr0 || bytes < 0x2c) return false;
    s->cr0 = gr0[0];
    s->id0 = gr0[8];
    s->id1 = gr0[9];
    s->id2 = gr0[10];
    unsigned n = s->groups = s->id0 & 255;
    if (!(s->id0 & (1u << 27)) || !n || s->id0 == ~0u || s->cr0 == ~0u ||
        (s->cr0 & 8) || 0x800 + n * 4 > 0xc00 || 0xc00 + n * 4 > bytes ||
        s->sid > 0x7fff) return false;
    s->slot = s->freeSlot = ~0u;
    s->matches = s->smr = s->s2cr = s->shared = s->valid = s->freeSlots = 0;
    for (unsigned i = 0; i < n; ++i) {
        unsigned smr = gr0[0x800 / 4 + i];
        if (!(smr >> 31)) {
            if (!s->freeSlots++) s->freeSlot = i;
            continue;
        }
        s->valid++;
        if (!m5_smr(s->sid, smr)) continue;
        s->matches++;
        s->slot = i;
        s->smr = smr;
        s->s2cr = gr0[0xc00 / 4 + i];
    }
    if (s->matches == 1 && !(s->s2cr & 0x30000)) {
        for (unsigned i = 0; i < n; ++i) {
            if (i == s->slot || !(gr0[0x800 / 4 + i] >> 31)) continue;
            if ((gr0[0xc00 / 4 + i] & 0x300ff) == (s->s2cr & 255)) s->shared++;
        }
    }
    return true;
}

static inline bool m5_found(const struct M5Report *s)
{
    unsigned type = (s->s2cr >> 16) & 3;
    return s->connected && s->matches == 1 && type < 3 &&
           (type || (s->s2cr & 255) < (s->id1 & 255));
}

static inline bool m5_poll_ready(unsigned enabled, unsigned iman, unsigned erdp)
{
    return enabled && (iman & 2) && ((iman & 1) || (erdp & 8));
}

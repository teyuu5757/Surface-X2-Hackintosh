// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// 27.3-0.7.6. Which cores work goes to first. The second group reaches 4.03 GHz and the first 3.42, and until now the system took the first free core,
// so that little work always ended on the slower ones. Now it takes a free fast one; if none is free the slower ones work as before. The masks are
// XNU's own (sched_perfcontrol_edge_cpu_rotation_bitmasks_set, by which Apple's power management moves work between cores).
// "sysctl debug.surface_cores": 1 so, 0 as before.
#pragma once
#include <IOKit/IOLib.h>
#include <sys/sysctl.h>
#include <kern/kern_types.h>
extern "C" void sched_perfcontrol_edge_cpu_rotation_bitmasks_set(uint32_t set, uint64_t preferred, uint64_t avoided);
extern "C" void sched_perfcontrol_update_recommended_cores_reason(uint64_t cores, processor_reason_t reason, uint32_t flags);

SYSCTL_DECL(_debug);
static int coresWanted = 1;
// 27.3-1.1.7, "sysctl debug.surface_floor": the lowest clock in MHz that a group keeps while pictures are shown and the disk rests (Governor::held in CpuScale.h). 1000 to 4000; 0, as after every
// start: what the firmware has started the group with, and 3000 at the least.
static int floorWanted = 0;
static int floorSwitch(struct sysctl_oid *, void *, int, struct sysctl_req *req)
{
    const int now = __atomic_load_n(&floorWanted, __ATOMIC_RELAXED);
    int wanted = 0, err = SYSCTL_OUT(req, &now, sizeof(now));
    if (err || !req->newptr) return err;
    if ((err = SYSCTL_IN(req, &wanted, sizeof(wanted)))) return err;
    if (wanted && (wanted < 1000 || wanted > 4000)) return EINVAL;
    __atomic_store_n(&floorWanted, wanted, __ATOMIC_RELAXED);
    return 0;
}
SYSCTL_OID_MANUAL(_debug, OID_AUTO, surface_floor, CTLTYPE_INT | CTLFLAG_RW | CTLFLAG_LOCKED, nullptr, 0, floorSwitch, "I", "Surface: the lowest clock with pictures in MHz, or 0");
// "sysctl debug.surface_floor_patience": how long a burst of work may last with that lower floor before it counts, in milliseconds at the usual clock (Governor::patience). 1 to 12.
static int patienceWanted = 3;
static int patienceSwitch(struct sysctl_oid *, void *, int, struct sysctl_req *req)
{
    const int now = __atomic_load_n(&patienceWanted, __ATOMIC_RELAXED);
    int wanted = 0, err = SYSCTL_OUT(req, &now, sizeof(now));
    if (err || !req->newptr) return err;
    if ((err = SYSCTL_IN(req, &wanted, sizeof(wanted)))) return err;
    if (wanted < 1 || wanted > 12) return EINVAL;
    __atomic_store_n(&patienceWanted, wanted, __ATOMIC_RELAXED);
    return 0;
}
SYSCTL_OID_MANUAL(_debug, OID_AUTO, surface_floor_patience, CTLTYPE_INT | CTLFLAG_RW | CTLFLAG_LOCKED, nullptr, 0, patienceSwitch, "I", "Surface: how long a burst may last with a lower floor, in ms");
// "sysctl debug.surface_clock_start": 1, the start of a program gives the faster group its highest clock at once, whatever it has; 0, as after every start, only with a lower floor that counts just then.
static int startsWanted = 0;
SYSCTL_OID_MANUAL(_debug, OID_AUTO, surface_clock_start, CTLTYPE_INT | CTLFLAG_RW | CTLFLAG_LOCKED, &startsWanted, 0, sysctl_handle_int, "I", "Surface: the start of a program gets the highest clock at once");
// 27.3-1.1.11, "sysctl debug.surface_quiet": the balanced mode by need (Governor::needs and CpuQuiet in CpuScale.h). 0: as until 27.3-1.1.9; 1: with little to do the slower group rests and the
// faster one works at the clock that is needed; 2: and with still less the faster group rests and the slower one works. 1 after every start since 27.3-1.1.12,
// and 2 since 27.3-1.1.18: beside a film the cores took 1959 mW with 0, 1081 with 1 and 675 with 2, and no picture more was late (measured, 27.3-1.1.17).
static int quietWanted = 2;
static int quietSwitch(struct sysctl_oid *, void *, int, struct sysctl_req *req)
{
    const int now = __atomic_load_n(&quietWanted, __ATOMIC_RELAXED);
    int wanted = 0, err = SYSCTL_OUT(req, &now, sizeof(now));
    if (err || !req->newptr) return err;
    if ((err = SYSCTL_IN(req, &wanted, sizeof(wanted)))) return err;
    if (wanted < 0 || wanted > 2) return EINVAL;
    __atomic_store_n(&quietWanted, wanted, __ATOMIC_RELAXED);
    return 0;
}
SYSCTL_OID_MANUAL(_debug, OID_AUTO, surface_quiet, CTLTYPE_INT | CTLFLAG_RW | CTLFLAG_LOCKED, nullptr, 0, quietSwitch, "I", "Surface: the balanced mode by need (0, 1, 2)");
// 27.3-1.1.19, "sysctl debug.surface_quiet_stay=1": with debug.surface_quiet=2 the work goes to the faster group later and comes back sooner (CpuQuiet, STAY).
// 1 after every start since 27.3-1.1.20, as the user wants it: what a Mac has on is on here.
static int stayWanted = 1;
static int staySwitch(struct sysctl_oid *, void *, int, struct sysctl_req *req)
{
    const int now = __atomic_load_n(&stayWanted, __ATOMIC_RELAXED);
    int wanted = 0, err = SYSCTL_OUT(req, &now, sizeof(now));
    if (err || !req->newptr) return err;
    if ((err = SYSCTL_IN(req, &wanted, sizeof(wanted)))) return err;
    if (wanted != 0 && wanted != 1) return EINVAL;
    __atomic_store_n(&stayWanted, wanted, __ATOMIC_RELAXED);
    return 0;
}
SYSCTL_OID_MANUAL(_debug, OID_AUTO, surface_quiet_stay, CTLTYPE_INT | CTLFLAG_RW | CTLFLAG_LOCKED, nullptr, 0, staySwitch, "I", "Surface: the work stays longer with the slower cores (0, 1)");
// 27.3-1.1.18, "sysctl debug.surface_film_floor": the lowest clock while small pictures come and nobody touches the machine, in MHz, as beside a film (CpuGovernor, FILM); 0: as with all pictures, 2200.
static int filmWanted = 0;
// "sysctl debug.surface_background": what threads in the background may ask for, in MHz (BackWork.h); 0: as much as all others.
static int backWanted = 1500;
// 27.3-1.1.19, "sysctl debug.surface_utility": the same for those of the class "utility", whose end somebody may wait for. Both in the balanced and the saving mode only.
// 2841: up to there a piece of work costs the chip about the same on the faster cores (390 uJ for a million additions at 2400 MHz, 399 at 2841), above it ever more (492 at 3033, 813 at 4000; measured on
// 27.3-1.1.18 with a still screen).
static int utilityWanted = 2841;
static int mhzSwitch(struct sysctl_oid *, void *arg, int least, struct sysctl_req *req)
{
    int *const which = static_cast<int *>(arg);
    const int now = __atomic_load_n(which, __ATOMIC_RELAXED);
    int wanted = 0, err = SYSCTL_OUT(req, &now, sizeof(now));
    if (err || !req->newptr) return err;
    if ((err = SYSCTL_IN(req, &wanted, sizeof(wanted)))) return err;
    if (wanted && (wanted < least || wanted > 4000)) return EINVAL;
    __atomic_store_n(which, wanted, __ATOMIC_RELAXED);
    return 0;
}
SYSCTL_OID_MANUAL(_debug, OID_AUTO, surface_film_floor, CTLTYPE_INT | CTLFLAG_RW | CTLFLAG_LOCKED, &filmWanted, 1000, mhzSwitch, "I", "Surface: the lowest clock beside a film in MHz, or 0");
SYSCTL_OID_MANUAL(_debug, OID_AUTO, surface_background, CTLTYPE_INT | CTLFLAG_RW | CTLFLAG_LOCKED, &backWanted, 300, mhzSwitch, "I", "Surface: the clock that work in the background may ask for in MHz, or 0");
SYSCTL_OID_MANUAL(_debug, OID_AUTO, surface_utility, CTLTYPE_INT | CTLFLAG_RW | CTLFLAG_LOCKED, &utilityWanted, 300, mhzSwitch, "I", "Surface: the clock that longer work (utility) may ask for in MHz, or 0");
// 27.3-1.1.14, "sysctl debug.surface_idle_clock=1": a group of cores that has no work falls to its lowest clock at once (IdleClock.h), and groups are closed sooner (CpuQuiet). In the balanced mode only.
// On after every start since 27.3-1.1.20, as a Mac does it: by itself once the driver has governed for a minute (IDLEDUE), when the system is up and all other drivers have begun. Until then, or until root has
// said 0 or 1, it reads as 0.
static constexpr int idleByItself = -1;
static int idleWanted = idleByItself;
static bool idleDue = false;
static int idleOn()
{
    const int said = __atomic_load_n(&idleWanted, __ATOMIC_RELAXED);
    return said == idleByItself ? __atomic_load_n(&idleDue, __ATOMIC_RELAXED) : said;
}
static int idleSwitch(struct sysctl_oid *, void *, int, struct sysctl_req *req)
{
    const int now = idleOn();
    int wanted = 0, err = SYSCTL_OUT(req, &now, sizeof(now));
    if (err || !req->newptr) return err;
    if ((err = SYSCTL_IN(req, &wanted, sizeof(wanted)))) return err;
    if (wanted != 0 && wanted != 1) return EINVAL;
    __atomic_store_n(&idleWanted, wanted, __ATOMIC_RELAXED);
    return 0;
}
// "sysctl debug.surface_idle_rest": how long a group must have rested the last time, in microseconds (IdleClock.h, THE LIMIT). For measuring; a start takes IdleClock::restUs again.
static constexpr int idleRestBuiltIn = 1000;
static int idleRest = idleRestBuiltIn;
static int restSwitch(struct sysctl_oid *, void *, int, struct sysctl_req *req)
{
    const int now = __atomic_load_n(&idleRest, __ATOMIC_RELAXED);
    int wanted = 0, err = SYSCTL_OUT(req, &now, sizeof(now));
    if (err || !req->newptr) return err;
    if ((err = SYSCTL_IN(req, &wanted, sizeof(wanted)))) return err;
    if (wanted < 200 || wanted > 20000) return EINVAL;
    __atomic_store_n(&idleRest, wanted, __ATOMIC_RELAXED);
    return 0;
}
SYSCTL_OID_MANUAL(_debug, OID_AUTO, surface_idle_rest, CTLTYPE_INT | CTLFLAG_RW | CTLFLAG_LOCKED, nullptr, 0, restSwitch, "I", "Surface: how long cores must have been without work before their clock falls the next time, in us");
SYSCTL_OID_MANUAL(_debug, OID_AUTO, surface_idle_clock, CTLTYPE_INT | CTLFLAG_RW | CTLFLAG_LOCKED, nullptr, 0, idleSwitch, "I", "Surface: cores without work have the lowest clock (0, 1)");
// "sysctl debug.surface_clock_first": the way without a message for the first group too (FastChannel::first), a step at a time, each only after the one before has gone well: 1 reads the word at three
// levels that are set by message; 2 writes the level that is set; 3 writes another one and the first again, and then it is used until the next start. 0: by message again.
static int firstWanted = 0, firstDone = 0;
static int firstSwitch(struct sysctl_oid *, void *, int, struct sysctl_req *req)
{
    const int now = __atomic_load_n(&firstWanted, __ATOMIC_RELAXED);
    int wanted = 0, err = SYSCTL_OUT(req, &now, sizeof(now));
    if (err || !req->newptr) return err;
    if ((err = SYSCTL_IN(req, &wanted, sizeof(wanted)))) return err;
    // The step that has been done is also the one that was wanted last, or one is waiting. Of two who ask at once only one gets it, and nobody puts a step behind one that is not over.
    int done = __atomic_load_n(&firstDone, __ATOMIC_ACQUIRE);
    if (done == 9 && !wanted) return 0;             // a step has failed, and messages are in use already
    if (done == 9 || wanted < 0 || wanted > 3 || (wanted && wanted != done + 1)) return EINVAL;
    return __atomic_compare_exchange_n(&firstWanted, &done, wanted, false, __ATOMIC_ACQ_REL, __ATOMIC_RELAXED) ? 0 : EBUSY;
}
SYSCTL_OID_MANUAL(_debug, OID_AUTO, surface_clock_first, CTLTYPE_INT | CTLFLAG_RW | CTLFLAG_LOCKED, nullptr, 0, firstSwitch, "I", "Surface: the first group's clock without a message (0, 1, 2, 3)");
// Not SYSCTL_INT: that makes a permanent one, and the kernel ends itself when a driver brings such a thing later (27.3-0.7.6).
SYSCTL_OID_MANUAL(_debug, OID_AUTO, surface_cores, CTLTYPE_INT | CTLFLAG_RW | CTLFLAG_LOCKED, &coresWanted, 0, sysctl_handle_int, "I", "Surface: the faster cores first");

namespace surface6 {
struct CorePick {
    static constexpr uint64_t slower = 0x03f, faster = 0xfc0;       // one set of twelve for the scheduler, numbered by groups (SurfaceCPU::run checks it)
    int now = 0;
    enum Rests : unsigned { Nobody, Slower, Faster } resting = Nobody;
    void begin() { sysctl_register_oid(&sysctl__debug_surface_quiet); sysctl_register_oid(&sysctl__debug_surface_idle_clock); sysctl_register_oid(&sysctl__debug_surface_idle_rest); sysctl_register_oid(&sysctl__debug_surface_film_floor); sysctl_register_oid(&sysctl__debug_surface_quiet_stay); sysctl_register_oid(&sysctl__debug_surface_background); sysctl_register_oid(&sysctl__debug_surface_utility); sysctl_register_oid(&sysctl__debug_surface_clock_first); sysctl_register_oid(&sysctl__debug_surface_cores); sysctl_register_oid(&sysctl__debug_surface_floor); sysctl_register_oid(&sysctl__debug_surface_floor_patience); sysctl_register_oid(&sysctl__debug_surface_clock_start); }
    // CAN: the clock of the faster group is governed. Now and then.
    void follow(bool can)
    {
        const int to = can && resting != Faster && __atomic_load_n(&coresWanted, __ATOMIC_RELAXED) == 1;
        prefer(to);
    }
    void prefer(int to)
    {
        if (to == now) return;
        now = to;
        sched_perfcontrol_edge_cpu_rotation_bitmasks_set(0, to ? faster : 0, to ? slower : 0);
    }
    // 27.3-1.0.21. The saver: the faster group is given no work and rests in its usual wait. XNU's own way for it, which Apple's power management uses when a Mac is warm: what runs there
    // moves to the others at its next stop, which comes at once. The cores stay in the system and are not switched off: they take their interrupts and the calls of other cores, and a
    // thread that is bound to one of them runs there (sched_prim.c, thread_select). Should the other six ever keep the scheduler's own thread waiting, XNU brings all of them back by itself.
    // 27.3-1.1.11: in the balanced mode either group, with little to do.
    void rest(Rests to)
    {
        if (to == resting) return;
        resting = to;
        sched_perfcontrol_update_recommended_cores_reason(to == Faster ? slower : to == Slower ? faster : ~0ull, REASON_CLPC_USER, 0);
    }
};
} // namespace surface6

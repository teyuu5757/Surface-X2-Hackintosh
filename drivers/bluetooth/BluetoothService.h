// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// BlueTool observes the same readiness format as the reference H4 transport.
// A root-only event counter cannot change the link, a UART or any controller.
#pragma once
extern "C" {
#include <sys/sysctl.h>
}
namespace surface6 {
namespace btservice {
static unsigned state, revision, queries, granted, events[7];
inline unsigned value(const unsigned &v) { return __atomic_load_n(&v,__ATOMIC_ACQUIRE); }
inline void increment(unsigned &v) { __atomic_fetch_add(&v,1,__ATOMIC_RELAXED); }
inline void set(unsigned &v,unsigned n) { __atomic_store_n(&v,n,__ATOMIC_RELEASE); }
static int stats(struct sysctl_oid *,void *,int,struct sysctl_req *req)
{
    increment(queries);
    const auto phase = value(state);
    x1e_bt_tty_stats tty{};
    if (phase==2 || phase==3) x1e_bt_tty_get_stats(&tty);
    const bool ready = phase==3 && tty.node_created && !tty.boot_state;
    if (ready) increment(granted);
    char output[128];
    const int n=snprintf(output,sizeof(output),"status=%u err=%u build=WCN7850.%04x\ntty: open=%u\n",
        ready ? 2 : 0, ready ? 0 : 1,value(revision),unsigned(tty.is_open));
    if (n<=0 || unsigned(n)>=sizeof(output)) return EINVAL;
    return SYSCTL_OUT(req,output,size_t(n)+1);
}
static int event(struct sysctl_oid *,void *,int,struct sysctl_req *req)
{
    if (!req->newptr || req->newlen!=sizeof(unsigned)) return EINVAL;
    unsigned n=0;
    int rc=SYSCTL_IN(req,&n,sizeof(n));
    if (rc) return rc;
    if (!n || n>=7) return EINVAL;
    increment(events[n]);
    return 0;
}
SYSCTL_OID_MANUAL(_debug,OID_AUTO,x1e_bt_stats,CTLTYPE_OPAQUE | CTLFLAG_RD | CTLFLAG_LOCKED,
                  nullptr,0,stats,"","Surface Bluetooth readiness");
SYSCTL_OID_MANUAL(_debug,OID_AUTO,surface_bt_event,CTLTYPE_INT | CTLFLAG_WR | CTLFLAG_LOCKED,
                  nullptr,0,event,"I","Surface BlueTool counters");
inline void install()
{
    sysctl_register_oid(&sysctl__debug_x1e_bt_stats);
    sysctl_register_oid(&sysctl__debug_surface_bt_event);
}
} // namespace btservice
} // namespace surface6

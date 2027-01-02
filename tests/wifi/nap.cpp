// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// A sleep of the machine, in every order in which the system, airportd and the Wi-Fi driver's own thread can come. The code is the real one: test_wifi_scan.py takes the component's switch (component.inc) and the
// driver's (driver.inc) from their files, and RadioNap is included. The thread may stand still anywhere in its step while the others go on.
#undef NDEBUG
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
#include "nw_abi.h"
#include "../../drivers/wifi/RadioWatch.h"
using surface6::RadioNap;
typedef uint8_t u8;
// The card's side: whether the interface is up, and whether the connection from before the sleep is still there.
static struct { bool running, old; unsigned opened, closed; int fails; } card;
static RadioNap nap;
static bool locked, spin;
static void inject();

// What the component's code asks for.
struct net_device {};
static net_device device, *primary = &device;
static struct { void (*before_radio_stop)(); } observer;
static bool radio_enabled;
static unsigned generation, epoch, active, boundary_lock, p2p_roc;
static struct { bool pending, enabled; unsigned revision; } radio;
static struct { int operation; } ui, queued_scan;
static bool active_scan_unscoped, join_waiting, scan_waiting, scan_ack_pending;
static struct nw_wifi_status status;
static unsigned long long sta_interactive_until_ms, sta_high_throughput_until_ms, sta_bulk_throughput_until_ms;
struct nw_control_builder {};
enum { NW_CONTROL_POWER_REQUEST, NW_CONTROL_ATTR_OPERSTATE, NW_ROC_END_PREEMPT_SLEEP };
struct Stats { int last_err; };
static Stats stats;
#define nw_wifi_stats stats
#define lx_log(...) ((void)0)
#define memzero_explicit(p, n) memset(p, 0, n)
static bool netif_running(net_device *) { return card.running; }
static void rtnl_lock() {}
static void rtnl_unlock() { inject(); }
static void snapshot_free() {}
static void dev_close(net_device *) { inject(); card.running = card.old = false; ++card.closed; inject(); }
static int dev_open(net_device *, void *) { inject(); if (card.fails) { --card.fails; return -110; } card.running = true; ++card.opened; inject(); return 0; }
static void lx_shared_spin_lock(unsigned *) { assert(!spin); spin = true; }
static void lx_shared_spin_unlock(unsigned *) { spin = false; inject(); }
static void sync_p2p_coex_locked() {}
static void request_p2p_preempt_locked(int) {}
static void nw_awdl_bridge_radio_off() {}
static int nw_cfg80211_event_begin(nw_control_builder *, u8 *, size_t, int, int) { return 0; }
static int nw_control_put_u32(nw_control_builder *, int, int) { return 0; }
static int nw_cfg80211_event_send(nw_control_builder *) { return 0; }
extern "C" void nw_wifi_status_get(struct nw_wifi_status *s) { *s = status; }
#include "component.inc"

// What the driver's code asks for.
static bool gPower, gLinkSuppressed, gJoinPending, gUsedPassphrase;
static int gAuthUpper, gAssocResult;
enum { kAssocFailed = 1, kEvPowerChanged = 1 };
static void scan_cache_never() {}
static void post_link_down(bool, int) {}
static int post_event(int, void *, int) { return 0; }
static void x1e_wifi_wake() {}
static void x1e_wifi_awdl_radio_power(int) {}
static void x1e_wifi_nap_lock(bool on) { assert(locked != on); locked = on; }
static bool x1e_wifi_nap_owed() { return nap.owed(); }
#include "driver.inc"

// The others, as X1EWifi.cpp has them (radioSleeps, radioBeat).
static int before;
static void event(char who)
{
    switch (who) {
    case 'S': x1e_wifi_nap_lock(true); if ((before = x1e_a80211_sleep()) >= 0) nap.asked(); x1e_wifi_nap_lock(false); break;
    case 'H': x1e_wifi_nap_lock(true); if (nap.woke()) x1e_a80211_back(); x1e_wifi_nap_lock(false); break;
    case 'A': power_to(true); break;            // airportd, at a wake
    case 'U': power_to(false); break;           // the user, in the menu
    }
}
// A plan: E runs the next event, W a step of the thread, in which the next MANY come at its AT-th pause.
struct Act { bool step; unsigned many, at; };
static std::string todo;
static unsigned next, due, pause;
static bool inside;
static void inject()
{
    if (!inside || spin || !due || pause--) return;
    inside = false;
    for (; due; --due) event(todo[next++]);
    inside = true;
}
static void step(unsigned many = 0, unsigned at = 0)
{
    const unsigned seen = nap.state(), from = next;
    due = many; pause = at; inside = true;
    component_step();
    inside = false;
    while (next < from + many) event(todo[next++]);         // it has fewer pauses than that
    due = 0;
    if (seen != RadioNap::None && seen != RadioNap::Over) { x1e_wifi_nap_lock(true); if (nap.stepped(seen)) x1e_a80211_back(); x1e_wifi_nap_lock(false); }
}
static unsigned plans;
static void play(unsigned was, const std::string &events, const std::vector<Act> &acts, bool power)
{
    const bool on = was != NW_STA_OFF;
    card = {on, on, 0, 0, 0}; nap = {}; locked = spin = false; radio = {false, on, 0}; radio_enabled = on; status = {}; status.state = decltype(status.state)(was);
    gPower = power; gLinkSuppressed = false; todo = events; next = 0; before = -2;
    for (const Act &a : acts) { if (a.step) step(a.many, a.at); else event(todo[next++]); }
    while (next < todo.size()) event(todo[next++]);
    for (unsigned i = 0; i < 4; ++i) step();
    ++plans;
    const bool user = events.find('U') != std::string::npos, want = power && !user;
    const bool real = card.running && radio_enabled, good = real == want && (status.state != NW_STA_OFF) == want && !radio.pending && radio.enabled == want && !card.old && (!on || card.closed) &&
                      (!power || events.find('S') != events.rfind('S') || before == int(was) || user);
    if (!good) {
        printf("was %u power %u events %s:", was, power, events.c_str());
        for (const Act &a : acts) a.step ? printf(" step(%u at %u)", a.many, a.at) : printf(" event");
        printf(" -> really on %d, state %u, pending %d, old connection %d, closed %u\n", real, unsigned(status.state), radio.pending, card.old, card.closed);
    }
    assert(good);
    if (!want) return;
    // Connected again, airportd's next "on" disturbs nobody.
    status.state = NW_STA_UP; card.old = true;
    const unsigned closed = card.closed;
    power_to(true); step();
    assert(status.state == NW_STA_UP && card.old && card.closed == closed && card.running);
}
static void all(unsigned was, const std::string &events, std::vector<Act> &acts, unsigned left, unsigned steps, bool power)
{
    play(was, events, acts, power);
    if (left) { acts.push_back({false, 0, 0}); all(was, events, acts, left - 1, steps, power); acts.pop_back(); }
    if (steps) for (unsigned many = 0; many <= left; ++many) for (unsigned at = 0; at < (many ? 8u : 1u); ++at) { acts.push_back({true, many, at}); all(was, events, acts, left - many, steps - 1, power); acts.pop_back(); }
}
int main()
{
    std::vector<Act> acts;
    for (unsigned was = NW_STA_OFF; was <= NW_STA_UP; ++was) for (const char *events : {"SH", "SAH", "SHA", "SAHA", "SHSH", "SAHSAH", "SHU", "SUH", "SAHU", "SHUSH"}) all(was, events, acts, unsigned(strlen(events)), 2, true);
    // Switched off by the user: a sleep changes nothing, before and behind it.
    for (const char *events : {"SH", "SHSH"}) all(NW_STA_OFF, events, acts, unsigned(strlen(events)), 2, false);
    // The first "on" fails, and the component leaves it off for good. Asked once more, as the driver does after five seconds, it comes.
    for (unsigned was = NW_STA_OFF; was <= NW_STA_UP; ++was) {
        play(was, "SH", {}, true);
        todo = "SH"; next = 0; event('S'); step(); card.fails = 1; event('H'); step(); step();
        assert(!card.running && status.state == NW_STA_OFF && !nap.owed());
        assert(x1e_a80211_back()); step();
        assert(card.running && status.state == NW_STA_IDLE);
    }
    printf("PASS a sleep of the machine in %u orders: an off that is late comes before any on, the old connection is gone, and the radio is on again; not if the user has switched it off\n", plans);
}

// SPDX-License-Identifier: BSD-2-Clause-Patent
// Single-owner polled GENI transport for the upstream BSD H4 / cu.BLTH front end.
// Only create it for an already running controller with a usable public identity.
#pragma once
#include <IOKit/IOPlatformExpert.h>
#include <IOKit/IODeviceTreeSupport.h>
#include "X1EBtH4.h"
#include "X1EBtTty.h"
#include "Bluetooth.h"
#include "BluetoothService.h"
#include "BluetoothDiscovery.h"
#include "BluetoothSpeed.h"
#include "BluetoothLine.h"
#include "BluetoothWake.h"
#include "../../platform/Platform.h"
#include "../../platform/Timeline.h"
#include "../../platform/QuietPace.h"

namespace surface6 {
// What BluetoothWake needs of the kernel: a wait of the driver's thread, and the serial engine's line of the interrupt controller (GIC_SPI 363 in glymur.dtsi,
// uart14). To switch it is one word of the distributor (GpuDriver.h).
extern "C" IOReturn armcpu_spi_attach(uint32_t line, bool edge, void (*handler)(void *), void *context, uint32_t *readback, uint64_t *router);
struct WakeLine {
    static constexpr unsigned id = 32 + 363, word = 4 * (id / 32), bit = 1u << (id % 32);
    Window gic{};
    uint32_t event = 0, code = 0, readback = 0;
    void arm(unsigned ms) { assert_wait_timeout(reinterpret_cast<event_t>(&event), THREAD_UNINT, ms, NSEC_PER_MSEC); }
    void cancel() { clear_wait(current_thread(), THREAD_AWAKENED); }
    bool block() { return thread_block(THREAD_CONTINUE_NULL) == THREAD_TIMED_OUT; }
    void wake() { thread_wakeup(reinterpret_cast<event_t>(&event)); }
    void let(bool on)
    {
        if (!gic.data) return;
        gic.set((on ? 0x100 : 0x180) + word, bit);
        __asm__ volatile("dsb sy" ::: "memory");
    }
    // The line is on when this returns true. It is taken once and never given back.
    bool take(void (*handler)(void *), void *context)
    {
        if (!gic.open(0x17000000, 4096, true)) { code = 1; return false; }
        if (((gic.get(4) & 31) + 1) * 32 <= id) { code = 2; return false; }
        uint64_t router = 0;
        code = unsigned(armcpu_spi_attach(id, false, handler, context, &readback, &router));
        // On, and a level.
        if (!code && (readback & 6) != 2) { let(false); code = 3; }
        return !code;
    }
};
template<class Registers>
struct BluetoothDriver {
    Registers regs{};
    sam::Uart<Registers,true> port{regs};
    Bluetooth check{};
    const PlatformClient *log = nullptr;
    LogPace pace{};
    M6Discovery discovery{};
    BluetoothSpeed speed{};
    const Shared *shared = nullptr;
    BluetoothLine<sam::Uart<Registers,true>> line{};
    BluetoothWake<WakeLine> wake{};
    static void rang(void *arg) { static_cast<BluetoothDriver *>(arg)->wake.ring(); }
    static void kicked(void *arg) { static_cast<BluetoothDriver *>(arg)->wake.kick(); }
    bool renewing = false;                              // the system has reset the controller, and with it the speed
    unsigned leaving = 0, left = 0;                     // the system ends; the line is slow again
    unsigned state = 0, failures = 0, sent = 0, received = 0, drops = 0, generation = 0, events = 0;
    static void add(unsigned &v, unsigned n = 1) { __atomic_fetch_add(&v,n,__ATOMIC_RELAXED); }
    static unsigned read(const unsigned &v) { return __atomic_load_n(&v,__ATOMIC_ACQUIRE); }
    void stage(unsigned n) { btservice::set(state,n); btservice::set(btservice::state,n); }

    static uint64_t now(void *arg) { return static_cast<BluetoothDriver *>(arg)->port.us()/1000; }
    static int send(void *arg, const uint8_t *p, size_t len)
    {
        auto &b = *static_cast<BluetoothDriver *>(arg);
        // No vendor downloads, commands, baud changes or edits to controller NV.
        if (!len || (len >= 4 && p[0] == 1 && (p[2] & 0xfc) == 0xfc)) {
            add(b.failures); return -1;
        }
        if (p[0]==2) b.discovery.acl(p,len,true);
        uint8_t frame[259];
        if (p[0]==1 && len<=sizeof(frame)) {
            memcpy(frame,p,len);
            b.discovery.command(frame,len);
            p=frame;
        }
        const bool resets = len == 4 && p[0] == 1 && p[1] == 3 && p[2] == 0x0c && b.speed.again();
        if (!b.line.put(b.port,p,unsigned(len),!resets)) { add(b.failures); return -1; }
        add(b.sent,unsigned(len));
        if (resets) b.renewing = true;
        return 0;
    }
    static int deliver(void *arg, const uint8_t *p, size_t n)
    {
        auto &b = *static_cast<BluetoothDriver *>(arg);
        if (!x1e_bt_tty_is_open() || x1e_bt_tty_open_gen() != b.generation) return 0;
        if (n && p[0]==2) b.discovery.acl(p,n,false);
        uint8_t frame[258];
        const unsigned converted=b.discovery.event(p,n,frame);
        if (converted) { p=frame; n=converted; }
        if (x1e_bt_tty_rx_space() < n || x1e_bt_tty_rx_push(p,n) != n) {
            add(b.drops); return -1;
        }
        return 0;
    }
    bool publish()
    {
        uint32_t encoding = 1, rate = speed.now;
        auto props = [&](IORegistryEntry *e) {
            return e->setProperty("transport-encoding",&encoding,sizeof(encoding)) &&
                   e->setProperty("transport-speed",&rate,sizeof(rate)) &&
                   e->setProperty("local-mac-address",check.local,sizeof(check.local));
        };
        auto *platform = IOService::getPlatform();
        auto *service = new IOService;
        if (!platform || !service || !service->init()) { OSSafeReleaseNULL(service); return false; }
        service->setName("bluetooth");
        if (!props(service) || !service->setProperty("device_type","bluetooth") ||
            !service->setProperty("compatible","qcom,wcn7850-bt") ||
            !service->setProperty("Built-In",kOSBooleanTrue) || !service->attach(platform)) {
            service->release(); return false;
        }
        auto *dt = IORegistryEntry::fromPath("/arm-io/bluetooth",gIODTPlane);
        if (dt) { props(dt); dt->release(); }
        service->registerService();
        service->release();
        return true;
    }
    void run(IOService *owner)
    {
        auto *storage = IONewZero(x1e_bt_h4,1);
        if (!storage) { stage(1); return; }
        auto &h4 = *storage;
        x1e_bt_h4_ops ops{this,send,deliver,now,nullptr,nullptr,nullptr};
        x1e_bt_h4_init(&h4,&ops,true,true,false);
        // As upstream: while AirDrop is on the same 2.4 GHz channels, the search for devices takes a tenth or a fifth of the time.
        x1e_bt_h4_set_coex_enabled(&h4,true);
        // Never use a shared fallback address from the reference platform.
        for (unsigned i=0; i<6; ++i) h4.fallback_rand_addr[i]=check.local[5-i];
        h4.fallback_rand_addr[5] |= 0xc0;
        if (x1e_bt_tty_init(kicked,nullptr,nullptr,this)) { IODelete(storage,x1e_bt_h4,1); stage(1); return; }
        x1e_bt_tty_set_ready(0,speed.now);
        stage(2);
        if (publish()) stage(3);
        milestone("SurfaceAtBluetooth");
        IOLog("Surface Bluetooth ready at %u ms\n",uptimeMs());
        QuietPace quiet{1, 5, 10, 20, 3000};
        // The system's end waits for this thread: kick() in SurfaceBluetooth::ending.
        if (wake.io.take(rang, this)) { port.interrupts(true); wake.begin(uptimeMs()); }
        while (!owner->isInactive() && !read(leaving)) {
            if (pace.due(port.us())) report();
            const unsigned gen = x1e_bt_tty_open_gen();
            if (gen != generation) { generation=gen; discovery.reset(); x1e_bt_h4_reset(&h4); }
            const unsigned air = shared ? Shared::read(shared->air) : 0;
            discovery.quiet = air != 0;
            if (bool(air & Shared::AirDrop) != h4.coex_2g_active && !h4.peer_asleep) x1e_bt_h4_set_coex_2g(&h4, air & Shared::AirDrop);
            // Read even while closed for in-band sleep/wake acknowledgements.
            uint8_t bytes[128];
            line.pull(port);
            // As upstream: with no room for a whole frame the rest waits here, then in the engine, and then the controller stops.
            const unsigned n = x1e_bt_tty_is_open() && x1e_bt_tty_rx_space() < 1200 ? 0 : line.take(bytes,sizeof(bytes));
            bool moved = n != 0;
            if (n) {
                add(received,n);
                const auto before = h4.stats.rx_evts;
                x1e_bt_h4_feed_rx(&h4,bytes,n);
                if (generation && x1e_bt_tty_is_open()) add(events,unsigned(h4.stats.rx_evts-before));
            }
            const bool open = x1e_bt_tty_is_open();
            if (open && x1e_bt_tty_tx_pending() && line.awake(port,h4.peer_asleep)) {
                const auto amount = x1e_bt_tty_tx_pop(bytes,sizeof(bytes));
                if (amount && gen == x1e_bt_tty_open_gen()) x1e_bt_h4_feed_tx(&h4,bytes,amount);
                moved |= amount != 0;
            }
            if (renewing) {
                renewing = false;
                uint8_t event[7];
                speed.renew(port, event);
                line.held = 0;
                h4.rx_pos = h4.rx_expected = 0;
                x1e_bt_h4_feed_rx(&h4,event,sizeof(event));
            }
            // At the high speed much can follow at once. 27.3-0.9.20: with nothing for 20 ms it is looked at every 5 ms instead of every one, after
            // three seconds every 10, as with nobody listening. A mouse or headphones send something every 7 to 15 ms and are served as before; what
            // comes all day are the calls of devices nearby, five to ten a second. The controller waits meanwhile (RTS), nothing gets lost.
            // 27.3-0.9.23: all this is only for as long as the interrupt is not relied on (BluetoothWake.h).
            const unsigned rest = quiet.rest(uptimeMs(), moved);
            if (!moved) wake.rest(uptimeMs(), open ? rest : 10, open && x1e_bt_tty_tx_pending(), line.held != 0, [&] {
                const unsigned had = line.held;
                line.pull(port);
                return line.held != had;
            });
        }
        wake.end();
        port.interrupts(false);
        speed.lower(port);
        __atomic_store_n(&left, 1u, __ATOMIC_RELEASE);
        x1e_bt_tty_set_ready(EIO,115200);
        IODelete(storage,x1e_bt_h4,1);
        stage(4);
    }
    // Counts alone: no names, addresses, keys or data.
    __attribute__((noinline)) void report()
    {
        if (!this->log) return;
        auto &h = *this;
        auto &log = *h.log;
        auto &d = discovery;
        const auto get=M6Discovery::get;
        log.line("Surface M61 btscan inquiries=%u completed=%u classic=%u legacy=%u extended=%u connectable=%u replies=%u names=%u converted=%u bad=%u adjusted=%u masks=%u vendor=%u scanerr=%x\n",
                     get(d.inquiries),get(d.completed),get(d.classic),get(d.legacy),get(d.extended),
                     get(d.connectable),get(d.replies),get(d.names),get(d.converted),get(d.bad),
                     get(d.adjusted),get(d.masks),get(d.vendor),get(d.scanErr));
        log.line("Surface M61 btpair starts=%u links=%u prompts=%u replies=%u auth=%u ssp=%u secure=%u disconnected=%u failed=%u last=%x reason=%u\n",
                     get(d.starts),get(d.links),get(d.prompts),get(d.responses),get(d.auth),get(d.bonded),
                     get(d.secure),get(d.disconnected),get(d.failures),get(d.last),get(d.reason));
        log.line("Surface M61 btair general=%x cancel=%u mode=%x filters=%u active=%u policy=%u visible=%u named=%u hid=%u requests=%u completed=%u cmderr=%x\n",
                     get(d.general),get(d.cancelled),get(d.mode),get(d.filters),get(d.active),get(d.policy),
                     get(d.discoverable),get(d.namedLinks),get(d.hid),get(d.nameRequests),get(d.nameReplies),get(d.cmdError));
        log.line("Surface M61 btclassic length=%u limit=%u strongest=%u reachable=%u lehost=%u announced=%u\n",
                     get(d.length),get(d.limit),get(d.strongest),get(d.reachable),get(d.leHost),get(d.leAnnounced));
        log.line("Surface M61 btsecurity outgoing=%u incoming=%u requests=%u responses=%u rejected=%u security=%u smperr=%u pinreq=%u confirms=%u declined=%u\n",
                     get(d.smpTx),get(d.smpRx),get(d.request),get(d.response),get(d.rejection),get(d.security),
                     get(d.smpError),get(d.pin),get(d.compares),get(d.decline));
        const auto &v = speed;
        log.line("Surface M61 btspeed now=%u found=%u answer=%u reset=%u changed=%u refused=%u resets=%u lost=%u garbage=%u tx=%u rx=%u\n",
                     v.now,v.found,v.answer,v.reset,v.raised,v.refused,v.resets,v.lost,v.garbage,port.s.tx,port.s.rx);
        log.line("Surface M61 btwake phase=%u rang=%u missed=%u empty=%u rounds=%u code=%x config=%x\n",
                     wake.trust.phase,get(wake.rang),wake.trust.missed,wake.empty,wake.rounds,wake.io.code,wake.io.readback);
        log.line("Surface M61 btflow wakes=%u deaf=%u stuck=%u longest=%u air=%u quiet=%u\n",
                     line.wakes,line.deaf,line.stuck,line.longest,
                     shared ? Shared::read(shared->air) : 0u,get(d.spared));
        const unsigned state = h.read(h.state);
        namespace service=btservice;
        auto counterBT = [](unsigned i){ return service::value(service::events[i]); };
        log.line("Surface M61 btos queries=%u granted=%u listening=%u scripts=%u ok=%u failed=%u restarted=%u refused=%u\n",
                     service::value(service::queries),service::value(service::granted),
                     counterBT(1),counterBT(2),counterBT(3),counterBT(4),counterBT(5),counterBT(6));
        if (state) {
            x1e_bt_tty_stats tty{};
            if (state >= 2) x1e_bt_tty_get_stats(&tty);
            log.line("Surface M61 transport state=%u node=%u opened=%u opens=%u writes=%u reads=%u outbound=%u inbound=%u events=%u drops=%u errors=%u\n",
                         state,unsigned(tty.node_created),unsigned(tty.is_open),unsigned(tty.opens),
                         unsigned(tty.tx_popped),unsigned(tty.rx_pushed),h.read(h.sent),h.read(h.received),h.read(h.events),
                         h.read(h.drops)+unsigned(tty.rx_dropped),h.read(h.failures)+line.errors);
        }
    }
    void close() { port.release(); regs.unmap(); }
};
} // namespace surface6

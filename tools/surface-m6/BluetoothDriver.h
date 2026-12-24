// SPDX-License-Identifier: MIT
// Single-owner polled GENI transport for the upstream BSD H4 / cu.BLTH front end.
// Only create it for an already running controller with a usable public identity.
#pragma once
#include <IOKit/IOPlatformExpert.h>
#include <IOKit/IODeviceTreeSupport.h>
#include "../stage1-kc/native-bt/X1EBtH4.h"
#include "../stage1-kc/native-bt/X1EBtTty.h"
#include "Bluetooth.h"
#include "BluetoothService.h"
#include "BluetoothDiscovery.h"

namespace surface6 {
template<class Registers>
struct BluetoothDriver {
    Registers regs{};
    sam::Uart<Registers,true> port{regs};
    Bluetooth check{};
    M6Discovery discovery{};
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
        while (len) {
            const unsigned n = len > 16 ? 16 : unsigned(len);
            if (!b.port.send(p,n)) { add(b.failures); return -1; }
            p += n;
            len -= n;
            add(b.sent,n);
        }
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
        uint32_t encoding = 1, speed = 115200;
        auto props = [&](IORegistryEntry *e) {
            return e->setProperty("transport-encoding",&encoding,sizeof(encoding)) &&
                   e->setProperty("transport-speed",&speed,sizeof(speed)) &&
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
        x1e_bt_h4_set_coex_enabled(&h4,false);
        // Never use a shared fallback address from the reference platform.
        for (unsigned i=0; i<6; ++i) h4.fallback_rand_addr[i]=check.local[5-i];
        h4.fallback_rand_addr[5] |= 0xc0;
        if (x1e_bt_tty_init(nullptr,nullptr,nullptr,nullptr)) { IODelete(storage,x1e_bt_h4,1); stage(1); return; }
        x1e_bt_tty_set_ready(0,115200);
        stage(2);
        if (publish()) stage(3);
        while (!owner->isInactive()) {
            const unsigned gen = x1e_bt_tty_open_gen();
            if (gen != generation) { generation=gen; discovery.reset(); x1e_bt_h4_reset(&h4); }
            // Read even while closed for in-band sleep/wake acknowledgements.
            uint8_t bytes[128];
            unsigned n = 0;
            while (n < sizeof(bytes)) {
                int rc = port.read(bytes[n]);
                if (rc < 0) { add(failures); break; }
                if (!rc) break;
                ++n;
            }
            if (n) {
                add(received,n);
                const auto before = h4.stats.rx_evts;
                x1e_bt_h4_feed_rx(&h4,bytes,n);
                if (generation && x1e_bt_tty_is_open()) add(events,unsigned(h4.stats.rx_evts-before));
            }
            const bool open = x1e_bt_tty_is_open();
            if (open && x1e_bt_tty_tx_pending()) {
                const auto amount = x1e_bt_tty_tx_pop(bytes,sizeof(bytes));
                if (amount && gen == x1e_bt_tty_open_gen()) x1e_bt_h4_feed_tx(&h4,bytes,amount);
            }
            IOSleep(open || n ? 1 : 10);
        }
        x1e_bt_tty_set_ready(EIO,115200);
        IODelete(storage,x1e_bt_h4,1);
        stage(4);
    }
    void close() { port.release(); regs.unmap(); }
};
} // namespace surface6

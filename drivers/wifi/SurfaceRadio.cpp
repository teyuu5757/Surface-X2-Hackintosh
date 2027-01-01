// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// rc31, Surface 2076 only. What has to be known before the Wi-Fi driver may start:
// the card behind PCIe4 is on, linked and set up as the firmware left it. It
// only reads, once, and then lets X1EWifi start. Until rc30 a part of the SAM's
// driver. The Ath12k driver is a separate component.
#include <IOKit/IOLib.h>
#include <IOKit/IOService.h>
#include <libkern/libkern.h>
#include <mach/kmod.h>
#include "../../diagnostics/Journal.h"
#include "../../platform/Evidence.h"
#include "../../platform/Timeline.h"
#include "../../platform/Window.h"
#include "Radio.h"
#include "../../platform/handoff/ProbeKernel.h"

#if M5_PORT != 3
#error "The tablet's drivers require the physical URS0 desktop"
#endif

class SurfaceRadio : public IOService {
    OSDeclareDefaultStructors(SurfaceRadio)
public:
    bool start(IOService *provider) override;
    void run();
private:
    void survey();
    void save();
    surface6::PlatformClient platform{};
    surface6::Evidence evidence{};
    surface6::Probe probe{};
};
OSDefineMetaClassAndStructors(SurfaceRadio, IOService)

bool SurfaceRadio::start(IOService *provider)
{
    if (!surface6::Evidence::wanted() || !IOService::start(provider)) return false;
    if (!surface6::launch<SurfaceRadio, &SurfaceRadio::run>(this)) return false;
    registerService();
    return true;
}

// No writes to PCIe, regulators or radio-enable pins. Absent/off devices stay off.
__attribute__((noinline)) void SurfaceRadio::survey()
{
    auto &log = platform;
    const unsigned board = evidence.board, pci = evidence.pci, fabric = evidence.fabric, net = evidence.net;
    using surface6::Window;
    Window pins, reset, gcc, clock, root, atu, endpoint, parf;
    surface6::Wifi wifi{};
    unsigned levels = 0, known = 0;
    const bool wlan = M6Has(board, M6_PCI), bt = M6Has(board, M6_RADIO);
    if ((wlan || bt) && pins.open(0xf174000, 8192)) {
        for (unsigned i = 0; i < 2; ++i) {
            if (i ? !wlan : !bt) continue;
            const unsigned config = pins.get(i * 4096), value = pins.get(i * 4096 + 4);
            if (config == UINT32_MAX || value == UINT32_MAX || (config & 0x3c)) continue;
            known |= 1u << i;
            if (value & (config & 0x200 ? 2u : 1u)) levels |= 1u << i;
        }
    }
    if (wlan && reset.open(0xf192000,4096)) {
        unsigned config = reset.get(0), value = reset.get(4);
        if (config != UINT32_MAX && value != UINT32_MAX && !(config & 0x3c)) {
            known |= 4;
            if (value & (config & 0x200 ? 2u : 1u)) levels |= 4;
        }
    }
    reset.close(); pins.close();
    log.line("Surface M61 radio known=%x levels=%x\n",known,levels);
    if (wlan && (levels & 6) == 6) wifi.read(gcc,clock,root,atu,endpoint,&parf,pci,fabric);
    probe.capture(board,fabric,pci,evidence.window,net,wifi,root,endpoint,platform.service);
    log.line("Surface M61 display snapshot=%u\n",unsigned(probe.mapped));
    endpoint.close(); atu.close(); root.close(); parf.close(); clock.close(); gcc.close();
    const auto *v=probe.pair[1].v;
    log.line("Surface M61 handover policy=%u attempts=%u mask=%x usec=%u\n",
                 unsigned(v[M66_iort_policy]),unsigned(v[M66_final_attempt]),
                 unsigned(v[M66_exit_info]&63),unsigned(v[M66_exit_info]>>32));
    log.line("Surface M61 wcn boot=%x current=%u\n",net,wifi.barSlot);
    log.line("Surface M61 bridge route=%u bases=%x id=%x klass=%x header=%u buses=%x cap=%x ltssm=%u reason=%u slot=%u\n",
                 wifi.route,wifi.bases,wifi.identity,wifi.klass,wifi.header,wifi.buses,wifi.cap,
                 wifi.ltssm,wifi.reject,wifi.slot);
    log.line("Surface M61 pcie cfgstatus=%x confirm=%x enabled=%x config=%x msi=%x vectors=%u bar=%x\n",
                 wifi.cfg,wifi.confirm,wifi.enabled,wifi.config,wifi.msi,wifi.vectors,wifi.bar);
    log.line("Surface M61 wifi stage=%u gdsc=%x clocks=%x lnk=%x mapped=%u match=%u cmd=%x pm=%u\n",
        wifi.stage,wifi.gdsc,wifi.clocks,wifi.lnk,wifi.mapped,wifi.match,wifi.command,wifi.pm);
    if (auto *r = getResourceService()) r->setProperty("SurfaceWlanAperture", wifi.aperture, 32);
    surface6::milestone("SurfaceAtRadio");
    if (wifi.match && wifi.route==2 && wifi.pm==0 && !wifi.command && wifi.vectors==32 &&
        wifi.msi==1 && wifi.bar==7 && (fabric&31)==31)
        publishResource("SurfaceWifiReady");
}

// The snapshot of the radio's address path goes into a file of its own, and that
// needs the Data volume: ten minutes at most, on this driver's thread alone.
__attribute__((noinline)) void SurfaceRadio::save()
{
    for (unsigned i = 0; i < 600 && !surface6::DataVolume::mounted(true); ++i) IOSleep(1000);
    auto *journal = IONewZero(sam::Journal, 1);
    if (!journal) return;
    auto &log = platform;
    const auto *v=probe.pair[1].v;
    const auto start=probe.us(nullptr);
    int saved=v[M66_session] ? journal->append(probe.pair,sizeof(probe.pair)) : EINVAL;
    const unsigned elapsed=unsigned(probe.us(nullptr)-start);
    log.line("Surface M61 capture token=%x efi=%u fat=%u fatus=%u mirror=%u kernel=%u usec=%u saved=%u writeus=%u atos=%u\n",
                 unsigned(v[M66_session]),unsigned(v[M66_efi_result]),unsigned(v[M66_file_result]),
                 unsigned(v[M66_file_us]),unsigned(M66Valid(&probe.pair[0],1)),unsigned(v[M66_result]),
                 unsigned(v[M66_elapsed_us]),unsigned(saved),elapsed,
                 v[M66_mmio_checked] ? unsigned((v[M66_idr0]>>15)&1) : 2u);
    IODelete(journal, sam::Journal, 1);
}

void SurfaceRadio::run()
{
    if (platform.find(5)) evidence.read();
    survey();
    save();
}

extern "C" kern_return_t surface_radio_start(kmod_info_t *, void *) { return KERN_SUCCESS; }
extern "C" kern_return_t surface_radio_stop(kmod_info_t *, void *) { return KERN_FAILURE; }

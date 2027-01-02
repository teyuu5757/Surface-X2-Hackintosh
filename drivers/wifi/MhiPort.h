// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// Numeric board ABI shared with the separately built MHI transport.
#pragma once
enum M6BootEvent {
    M6PowerOn=1, M6Reset, M6BootRom, M6Contexts, M6File, M6BhiBuffer,
    M6BhiSubmit, M6BhiReply, M6Ready, M6Vector, M6BhieSubmit, M6BhieReply, M6Mission
};
enum M6PciPoint {
    M6Armed=1, M6BeforeReset, M6AfterReset, M6MsiOn, M6RomStable,
    M6Doorbell, M6Submitted, M6Response, M6ReadyMmio, M6Shutdown
};
enum M6RadioPoint {
    M6Target=1, M6BoardExact, M6BoardDefault, M6BoardReference,
    M6BoardMissing, M6Regulatory, M6BoardSent, M6RadioSwitch, M6BoardLegacy
};
#ifdef __cplusplus
extern "C" {
#endif
int surface_mhi_window(unsigned long long *start, unsigned long long *last);
void surface_wifi_pci(unsigned phase);
void surface_wifi_board(unsigned phase, unsigned chip, unsigned board, int result);
// 27.3-0.0.2, what the radio does on the air: 0 a scan of N channels begins, 1 it
// has ended, 2 one for the country's code begins, 3 that one is left out. 27.3-0.9.31:
// 4, the driver's own thread comes by, every two seconds once there is an interface. 27.3-1.1.6: 5, the firmware has been told whether
// the radio may sleep between packets; N: bit 0 it may, bit 1 that could not be sent.
void surface_wifi_air(unsigned step, unsigned n);
// 27.3-1.1.8: whether it may now. Asked by the driver's own thread each time that it comes by (X1EWifi.cpp).
int surface_wifi_wants_rest(void);
// Two capital letters, from WifiCountry.h. 0, or a negative errno.
int surface_wifi_country(const char *code);
int surface_mhi_settle(void);
int surface_mhi_context(const void *ptr, unsigned long long bus, unsigned long long len, unsigned index);
int surface_mhi_programmed(unsigned low, unsigned high, unsigned size);
void surface_mhi_debug(unsigned low, unsigned high, unsigned detail);
int surface_mhi_sync(const void *ptr, unsigned long long bus, unsigned long long len, int vector);
void surface_mhi_mark(unsigned event, int result, unsigned ee, unsigned state, unsigned pm,
                      unsigned status, unsigned error);
#ifdef __cplusplus
}
#endif

// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
#include "WifiScanPolicy.h"
#include <assert.h>

int main(void)
{
    struct sheng_wifi_air air = {0};
    const uint32_t channels[] = {2412, 5180};
    const uint64_t settled = SHENG_WIFI_LINK_SETTLE_MS;
    const uint64_t now = settled + 1;
    assert(!sheng_wifi_scan_on_air(&air, ShengWifiLinkJoining, 0, true, channels, 2, now));
    assert(!sheng_wifi_scan_on_air(&air, ShengWifiLinkUp, settled - 1, true, channels, 2, now));
    assert(sheng_wifi_scan_on_air(&air, ShengWifiLinkUp, settled, true, channels, 2, now));

    sheng_wifi_air_mark(&air, channels, 1, now);
    assert(!sheng_wifi_scan_on_air(&air, ShengWifiLinkUp, settled, true, channels, 1, now));
    assert(sheng_wifi_scan_on_air(&air, ShengWifiLinkUp, settled, true, channels, 2, now));
    assert(sheng_wifi_scan_on_air(&air, ShengWifiLinkUp, settled, true, channels, 1,
                                  now + SHENG_WIFI_RESCAN_MS));
    return 0;
}

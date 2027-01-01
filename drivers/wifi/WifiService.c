// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// launchd owns retries. Do not start the client until the kernel control
// socket and en0 are attached. Never print or pass credentials here.
#include <errno.h>
#include <stdlib.h>
#include <sys/sysctl.h>
#include <unistd.h>
int main(void)
{
    if (geteuid() != 0) return EXIT_FAILURE;
    for (unsigned i=0; i<240; ++i) {
        unsigned ready=0;
        size_t n=sizeof(ready);
        if (!sysctlbyname("debug.surface_wifi_ready",&ready,&n,NULL,0) &&
            n==sizeof(ready) && ready==1) {
            execl("/usr/local/libexec/x1e-wpa_supplicant","x1e-wpa_supplicant",
                  "-Dsheng","-ien0","-c/usr/local/etc/x1e-wifi/wpa_supplicant.conf",
                  "-s","-qq",(char *)NULL);
            return errno ? EXIT_FAILURE : EXIT_SUCCESS;
        }
        sleep(1);
    }
    return EXIT_SUCCESS;
}

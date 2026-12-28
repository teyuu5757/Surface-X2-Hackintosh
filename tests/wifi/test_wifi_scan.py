# SPDX-License-Identifier: MIT
from pathlib import Path
import runpy
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "diagnostics"))
import report


class ScanBridge(unittest.TestCase):
    def test_user_client(self):
        # Use the actual en0 code for the two selector layouts and copies.
        src = (ROOT / "drivers/wifi/X1EEthernet.cpp").read_text()
        code = src[src.index("class X1EWifiUserClient : public IOUserClient"):]
        constants = src[src.index("constexpr uint32_t kA80211CardCaps"):].splitlines()[:6]
        sizes = code[code.index("    enum {"):code.index("    };")+6]
        methods = code[code.index("    static IOReturn answerByte"):code.index("\n};")]
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp)
            (path/"user_client.inc").write_text(
                "\n".join("static "+s for s in constants)+"\n"+sizes+"\n"+methods.replace(" override", ""))
            subprocess.run(["clang++", "-std=c++17", "-DSURFACE_2076=1", "-O1", "-Wall", "-Wextra", "-Werror",
                            "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
                            "-I", tmp, Path(__file__).with_name("wifi_scan_bridge.cpp"), "-o", path/"scan"], check=True)
            subprocess.run([path/"scan"], check=True, timeout=15)

    def test_notice(self):
        # Whether airportd hears of the driver, whatever comes first.
        with tempfile.TemporaryDirectory() as tmp:
            subprocess.run(["clang++", "-std=c++17", "-O1", "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined",
                            Path(__file__).with_name("notice.cpp"), "-o", Path(tmp)/"notice"], check=True)
            subprocess.run([Path(tmp)/"notice"], check=True, timeout=15)

    def test_country(self):
        # The code that surface_mhi.py puts into ath12k's mac.c, with a clock of its own.
        code = runpy.run_path(str(ROOT / "drivers/wifi/surface_mhi.py"))["COUNTRY"]
        with tempfile.TemporaryDirectory() as tmp:
            source = Path(tmp) / "country.c"
            source.write_text("""#include <assert.h>
#include <stdbool.h>
#define ATH12K_SCAN_11D_INTERVAL 600000
#define msecs_to_jiffies(x) ((unsigned long)(x))
#define time_after(a, b) ((long)((b) - (a)) < 0)
#define time_before(a, b) time_after(b, a)
enum { ATH12K_11D_IDLE, ATH12K_11D_PREPARING, ATH12K_11D_RUNNING };
struct ath12k { int state_11d; };
static unsigned long jiffies = 1000;
""" + code + """
static void begin(struct ath12k *ar) { ar->state_11d = ATH12K_11D_RUNNING; surface_11d_running = true; surface_11d_began = jiffies; }
int main(void)
{
    struct ath12k ar = {0};
    assert(!surface_11d_wanted(1, false) && !surface_11d_wanted(8, false));     /* the scan before the join */
    assert(surface_11d_wanted(11, false) && surface_11d_wanted(1, true));
    begin(&ar); jiffies += 300; surface_11d_stopped(&ar);                       /* cut short: again next time */
    assert(!surface_11d_running && surface_11d_wanted(11, false));
    begin(&ar); jiffies += 7000; surface_11d_stopped(&ar);
    assert(!surface_11d_wanted(41, false) && !surface_11d_wanted(3, true));
    jiffies += 599000; assert(!surface_11d_wanted(41, false));
    jiffies += 2000; assert(surface_11d_wanted(41, false));
    surface_11d_known = false; begin(&ar); ar.state_11d = ATH12K_11D_IDLE; jiffies += 100;     /* an answer */
    surface_11d_stopped(&ar); assert(!surface_11d_wanted(41, true));
    surface_11d_stopped(&ar);
    return 0;
}
""")
            subprocess.run(["clang", "-std=gnu11", "-Wall", "-Werror", "-fsanitize=address,undefined", source,
                            "-o", Path(tmp)/"country"], check=True)
            subprocess.run([Path(tmp)/"country"], check=True, timeout=15)

    def test_summary(self):
        lines = ["tablet board=100ff pci=46b3804 fabric=ff", "revision build=15",
                 "wlan window=3f0c801 aperture=1 stage=16 fault=0 files=7 gate=0 sidbits=20 mmu=0 mhi=1",
                 "network driver=9 code=0 scans=25 bss=35 connection=1 auth=1 attached=1 server=1"]
        def checks(*rows):
            boot, = report.summaries([dict(bootUUID="fixture", eventMessage="Surface M61 "+s)
                                      for s in [*lines, *rows]])
            return boot["checks"]
        uc = "wifiuc opened=2 selected=1 dispatched=17 fallback=0 rejected=0 lasterror=0"
        reads = ("wifilist records=4 lists=1 longest=4 empty=1 skipped=2 requests=3 faults=0 "
                 "lastfault=0 updates=2 done=3")
        join = "wifijoin joins=1 accepted=1 linked=0 lost=0 outcome=4 eventerror=0"
        self.assertNotIn("wifi_list_complete", checks())
        ok = checks(uc, reads, join)
        for key in ("client_opened", "client_used", "records_copied", "list_ended", "list_complete",
                    "cache_notified", "join_requested"):
            self.assertTrue(ok["wifi_"+key], key)
        self.assertFalse(ok["wifi_link_seen"])
        self.assertTrue(checks(uc, reads, join.replace("linked=0", "linked=1"))["wifi_link_seen"])
        for incomplete in (reads.replace("faults=0 lastfault=0", "faults=1 lastfault=35"),
                           reads.replace("lists=1 longest=4","lists=0 longest=0")):
            self.assertFalse(checks(uc, incomplete)["wifi_list_complete"])
        self.assertFalse(checks(uc.replace("dispatched=17", "dispatched=0"), reads)["wifi_list_complete"])
        for bad in (reads.replace("longest=4","longest=5"), reads.replace("records=4","records=0"),
                    reads+" extra=1", uc.replace("opened=2","opened=-1"), join.replace("lost=0","lost=abc")):
            self.assertIsNone(report.decode("Surface M61 "+bad))

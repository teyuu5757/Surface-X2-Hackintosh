# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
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
        parts = runpy.run_path(str(ROOT / "drivers/wifi/surface_mhi.py"))
        code = parts["COUNTRY"] + parts["NATION"]
        with tempfile.TemporaryDirectory() as tmp:
            source = Path(tmp) / "country.c"
            source.write_text("""#include <assert.h>
#include <stdbool.h>
#include <stddef.h>
#define ATH12K_SCAN_11D_INTERVAL 600000
#define msecs_to_jiffies(x) ((unsigned long)(x))
#define time_after(a, b) ((long)((b) - (a)) < 0)
#define time_before(a, b) time_after(b, a)
enum { ATH12K_11D_IDLE, ATH12K_11D_PREPARING, ATH12K_11D_RUNNING };
#include <errno.h>
#define spin_lock_bh(x) assert(!(*(x))++)
#define spin_unlock_bh(x) assert(!--(*(x)))
struct ath12k_hw_params { bool current_cc_support; };
struct ath12k_base { int base_lock, workqueue, update_11d_work; char new_alpha2[2]; struct ath12k_hw_params *hw_params; };
struct ath12k_hw { bool regd_updated; };
struct ath12k { int state_11d; bool regdom_set_by_user; struct ath12k_base *ab; struct ath12k_hw *ah; };
static unsigned long jiffies = 1000;
static int queued;
#define queue_work(queue, work) ((void)(queue), ++*(work), ++queued)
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

    /* The access points know it, too. */
    struct ath12k_hw_params hw = {true}; struct ath12k_base ab = {.hw_params = &hw}; struct ath12k_hw ah = {true};
    surface_11d_known = false;
    assert(surface_wifi_country("AU") == -ENODEV);                              /* no scan yet */
    ar.ab = &ab; ar.ah = &ah; surface_country_radio = &ar;
    begin(&ar); assert(surface_wifi_country("AU") == -EBUSY && !queued);        /* the firmware is about to say it */
    surface_11d_running = false; ar.regdom_set_by_user = true;
    assert(surface_wifi_country("AU") == -ENODEV); ar.regdom_set_by_user = false;
    hw.current_cc_support = false; assert(surface_wifi_country("AU") == -ENODEV && !queued); hw.current_cc_support = true;
    assert(!surface_wifi_country("AU") && queued == 1 && ab.update_11d_work == 1 && !ab.base_lock);
    assert(ab.new_alpha2[0] == 'A' && ab.new_alpha2[1] == 'U' && !ah.regd_updated);
    assert(!surface_11d_wanted(41, false)); jiffies += 601000; assert(surface_11d_wanted(41, false));   /* later the firmware may check */
    return 0;
}
""")
            subprocess.run(["clang", "-std=gnu11", "-Wall", "-Werror", "-fsanitize=address,undefined", source,
                            "-o", Path(tmp)/"country"], check=True)
            subprocess.run([Path(tmp)/"country"], check=True, timeout=15)

    def test_country_vote(self):
        with tempfile.TemporaryDirectory() as tmp:
            for name in ("country", "scan_cache_notify", "link"):
                subprocess.run(["clang++", "-std=c++17", "-O1", "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined",
                                "-fno-sanitize-recover=all", Path(__file__).with_name(name + ".cpp"), "-o", Path(tmp)/name], check=True)
                subprocess.run([Path(tmp)/name], check=True, timeout=15)
        row = report.decode("Surface M61 wificountry learnt=1 told=1 agree=5 networks=7 error=0 later=3")[1]
        self.assertEqual((row["agree"], row["networks"]), (5, 7))
        for bad in ("agree=3", "agree=8"):
            self.assertIsNone(report.decode(f"Surface M61 wificountry learnt=1 told=1 {bad} networks=7 error=0 later=3"))

    def test_country_in_the_component(self):
        # Every place in upstream's file that the code goes into is there once, and the way of the firmware's own answer is as it was read.
        ath = ROOT / "build/ath12k/src/deps/linux/drivers/net/wireless/ath/ath12k"
        if not (ath / "mac.c").is_file():
            self.skipTest("the Wi-Fi component is not here")
        text = runpy.run_path(str(ROOT / "drivers/wifi/surface_mhi.py"))["country"]((ath / "mac.c").read_text())
        self.assertLess(text.index("surface_wifi_country(const char *code)"), text.index("surface_country_radio = ar;"))
        event = (ath / "wmi.c").read_text().split("static int ath12k_reg_11d_new_cc_event(")[1].split("\n}\n")[0]
        for step in ("&ab->new_alpha2", "ar->ah->regd_updated = false;", "queue_work(ab->workqueue, &ab->update_11d_work);"):
            self.assertEqual(event.count(step) > 0, True, step)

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

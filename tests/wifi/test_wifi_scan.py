# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
from pathlib import Path
import re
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

    def test_sleep(self):
        """Whether the radio may sleep between packets gets to the firmware: the real code of ath12k's mac.c as surface_mhi.py leaves it, on a radio that writes down what it is told."""
        linux = ROOT / "build/ath12k/src/deps/linux"
        if not (linux / "drivers/net/wireless/ath/ath12k/mac.c").is_file():
            self.skipTest("the Wi-Fi component is not here")
        raw = (linux / "drivers/net/wireless/ath/ath12k/mac.c").read_text()
        body = lambda text, head: head + text.split("\n" + head, 1)[1].split("\n}\n", 1)[0] + "\n}\n"
        # Why it needs us: mac80211 says it by way of the interface, and there upstream's driver does not look. Once it does, SLEEP has to go.
        flags = (linux / "net/mac80211/main.c").read_text().split("#define BSS_CHANGED_VIF_CFG_FLAGS (")[1].split(")")[0]
        self.assertIn("BSS_CHANGED_PS", flags)
        self.assertIn("ieee80211_vif_cfg_change_notify(sdata, BSS_CHANGED_PS);", (linux / "net/mac80211/mlme.c").read_text())
        self.assertNotIn("BSS_CHANGED_PS", body(raw, "void ath12k_mac_op_vif_cfg_changed("))
        text = runpy.run_path(str(ROOT / "drivers/wifi/surface_mhi.py"))["sleep"](raw)
        changed = body(text, "void ath12k_mac_op_vif_cfg_changed(")
        self.assertTrue(changed.endswith("\n\tif (changed & BSS_CHANGED_PS)\n\t\tsurface_sleep(hw, vif);\n}\n"))
        with tempfile.TemporaryDirectory() as tmp:
            source = Path(tmp) / "sleep.c"
            source.write_text("""#include <assert.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
typedef unsigned char u8;
enum { NL80211_IFTYPE_STATION = 2, NL80211_IFTYPE_AP = 3, IEEE80211_MLD_MAX_NUM_LINKS = 15 };
enum wmi_sta_powersave_param { WMI_STA_PS_PARAM_INACTIVITY_TIME = 4 };
enum wmi_sta_ps_mode { WMI_STA_PS_MODE_DISABLED, WMI_STA_PS_MODE_ENABLED };
enum { WMI_VDEV_PARAM_DTIM_POLICY = 77 };
struct ieee80211_conf { int dynamic_ps_timeout; };
struct ieee80211_hw { int wiphy; struct ieee80211_conf conf; };
struct ieee80211_bss_conf { int beacon_int; };
struct ath12k_link_vif;
struct ath12k_vif { unsigned long links_map; bool ps; struct ath12k_link_vif *link[16]; struct ieee80211_vif *vif; };
struct ieee80211_vif { int type; const char *addr; struct { bool ps; } cfg; struct ath12k_vif own; };
struct ath12k_hw_params { bool supports_sta_ps; };
struct ath12k_base { struct ath12k_hw_params *hw_params; };
struct ath12k { struct ath12k_base *ab; struct ieee80211_hw *hw; };
struct ath12k_link_vif { struct ath12k *ar; struct ath12k_vif *ahvif; bool is_created; int vdev_id, link_id; };
#define ath12k_vif_to_ahvif(v) (&(v)->own)
#define ath12k_ar_to_hw(ar) ((ar)->hw)
#define wiphy_dereference(w, p) ((void)(w), (p))
#define for_each_set_bit(i, map, n) for ((i) = 0; (i) < (n); ++(i)) if (*(map) >> (i) & 1)
#define lockdep_assert_wiphy(w) ((void)(w))
#define ieee80211_tu_to_usec(x) ((x) * 1024)
#define ath12k_warn(ab, ...) ((void)(ab), printf(__VA_ARGS__))
#define ath12k_dbg(ab, kind, ...) ((void)(ab))
static char told[400];
static int fails;
static struct ieee80211_bss_conf beacon = {100};
static struct ieee80211_bss_conf *ath12k_mac_get_link_bss_conf(struct ath12k_link_vif *a) { (void)a; return &beacon; }
#define SAY(...) snprintf(told + strlen(told), sizeof told - strlen(told), __VA_ARGS__)
static int ath12k_wmi_vdev_set_param_cmd(struct ath12k *ar, int id, int what, int v) { (void)ar; SAY("vdev%d param%d=%d ", id, what, v); return 0; }
static int ath12k_wmi_set_sta_ps_param(struct ath12k *ar, int id, int what, int v) { (void)ar; SAY("sta%d param%d=%d ", id, what, v); return 0; }
static int ath12k_wmi_pdev_set_ps_mode(struct ath12k *ar, int id, int mode) { (void)ar; SAY("mode%d=%d ", id, mode); return fails; }
static void surface_wifi_air(unsigned step, unsigned n) { SAY("air%u=%u ", step, n); }
""" + runpy.run_path(str(ROOT / "drivers/wifi/surface_mhi.py"))["SLEEP"] + body(text, "static void ath12k_mac_vif_setup_ps(struct ath12k_link_vif *arvif)\n{") + """
#define TOLD(s) (strcmp(told, s) ? (printf("told: %s\\n", told), 0) : (told[0] = 0, 1))
int main(void)
{
    struct ath12k_hw_params can = {true}, cannot = {false};
    struct ath12k_base ab = {&can};
    struct ieee80211_hw hw = {0};
    struct ath12k ar = {&ab, &hw};
    struct ieee80211_vif vif = {.type = NL80211_IFTYPE_STATION, .addr = ""};
    struct ath12k_link_vif link = {&ar, &vif.own, true, 7, 0};
    vif.own.vif = &vif; vif.own.links_map = 1; vif.own.link[0] = &link;
    vif.cfg.ps = true; surface_sleep(&hw, &vif);
    assert(TOLD("vdev7 param77=3 sta7 param4=102 mode7=1 air5=1 ") && vif.own.ps);
    vif.cfg.ps = false; surface_sleep(&hw, &vif);
    assert(TOLD("mode7=0 air5=0 ") && !vif.own.ps);                 /* awake again: one word, and no more */
    fails = -5; vif.cfg.ps = true; surface_sleep(&hw, &vif); fails = 0;
    assert(strstr(told, "air5=3 ")); told[0] = 0;
    link.is_created = false; surface_sleep(&hw, &vif); assert(TOLD("")); link.is_created = true;
    ab.hw_params = &cannot; surface_sleep(&hw, &vif); assert(TOLD("")); ab.hw_params = &can;
    vif.own.link[0] = NULL; surface_sleep(&hw, &vif); assert(TOLD("")); vif.own.link[0] = &link;
    vif.type = NL80211_IFTYPE_AP; surface_sleep(&hw, &vif); assert(TOLD(""));
    return 0;
}
""")
            subprocess.run(["clang", "-std=gnu11", "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined", "-fno-sanitize-recover=all", source, "-o", Path(tmp) / "sleep"], check=True)
            subprocess.run([Path(tmp) / "sleep"], check=True, timeout=15)
        # After every start the radio may sleep whenever nothing much is sent, beside a lit display as well (RadioRest.h).
        driver = (ROOT / "drivers/wifi/X1EWifi.cpp").read_text()
        self.assertIn("static int gRestWish = 2, gRestLevel;", driver)
        self.assertIn("static int gDarkWish = 1;", driver)

    def test_radio_rests_in_the_dark(self):
        """When the radio may sleep because the display is dark (RadioRest.h), and that cfg80211 is asked once for each change, as soon as the driver's thread comes by."""
        with tempfile.TemporaryDirectory() as tmp:
            program = Path(tmp) / "rest"
            subprocess.run(["clang++", "-std=c++17", "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined", "-fno-sanitize-recover=all", ROOT / "tests/wifi/rest.cpp", "-o", program], check=True)
            subprocess.run([program], check=True, timeout=15)
            source = Path(tmp) / "ask.c"
            source.write_text("""#include <assert.h>
#include <stdio.h>
#include <string.h>
struct wiphy { int id; };
struct net_device;
struct cfg80211_ops { int (*set_power_mgmt)(struct wiphy *, struct net_device *, int, int); };
struct cfg80211_registered_device { const struct cfg80211_ops *ops; struct wiphy wiphy; };
struct wireless_dev { struct wiphy *wiphy; int ps; };
struct net_device { struct wireless_dev *ieee80211_ptr; };
static struct cfg80211_ops ops;
static struct cfg80211_registered_device card = {&ops, {1}};
static struct wireless_dev wdev = {&card.wiphy, 0};
static struct net_device en0 = {&wdev}, *there;
static int wanted, asked, last, fails, rtnl, wiphy;
#define wiphy_to_rdev(w) ((void)(w), &card)
#define lx_log(level, ...) ((void)(level))
static struct net_device *nw_cfg80211_primary(void) { return there; }
static int surface_wifi_wants_rest(void) { return wanted; }
static void rtnl_lock(void) { assert(!rtnl++); }
static void rtnl_unlock(void) { assert(!--rtnl); }
static void wiphy_lock(struct wiphy *w) { (void)w; assert(rtnl && !wiphy++); }
static void wiphy_unlock(struct wiphy *w) { (void)w; assert(!--wiphy); }
static int ask(struct wiphy *w, struct net_device *dev, int on, int timeout) { assert(w && dev == there && timeout == -1 && rtnl && wiphy); ++asked; last = on; return fails; }
""" + runpy.run_path(str(ROOT / "drivers/wifi/surface_mhi.py"))["REST"] + """
int main(void)
{
    surface_rest(); assert(!asked);                                         /* nobody wants it, as after a start */
    wanted = 1; surface_rest(); assert(!asked);                             /* no interface yet: later */
    there = &en0; surface_rest(); assert(!asked);                           /* a card that cannot */
    ops.set_power_mgmt = ask; surface_rest(); surface_rest(); assert(asked == 1 && last == 1 && wdev.ps == 1);
    wanted = 0; surface_rest(); surface_rest(); assert(asked == 2 && !last && !wdev.ps);
    fails = -5; wanted = 1; surface_rest(); surface_rest(); assert(asked == 3 && !wdev.ps);     /* one that has refused is not asked again for the same */
    return rtnl || wiphy;
}
""")
            subprocess.run(["clang", "-std=gnu11", "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined", "-fno-sanitize-recover=all", source, "-o", Path(tmp) / "ask"], check=True)
            subprocess.run([Path(tmp) / "ask"], check=True, timeout=15)

    def test_a_connection_that_carries_nothing(self):
        """RadioWatch.h, and how the driver uses it: what stands is not switched on again, and for a sleep of the machine the radio goes off and comes back."""
        with tempfile.TemporaryDirectory() as tmp:
            subprocess.run(["clang++", "-std=c++17", "-O1", "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined", "-fno-sanitize-recover=all", ROOT / "tests/wifi/watch.cpp",
                            "-o", Path(tmp) / "watch"], check=True)
            print(subprocess.run([Path(tmp) / "watch"], check=True, timeout=20, capture_output=True, text=True).stdout, end="")
        driver = (ROOT / "drivers/wifi/X1EWifi.cpp").read_text()
        # Whoever was connected or about to be is waited for behind a sleep.
        self.assertIn("const bool had = gNap.before >= NW_STA_AUTH;", driver)
        self.assertIn("if (had) gWatch.expect(now);", driver)
        # No name and no address gets into the journal by way of the component's words.
        self.assertEqual(re.findall(r"gVoice\.line\(\"Surface M61 radioword[^;]*;", driver), ['gVoice.line("Surface M61 radioword level=%u at=%u %s\\n", w.level, w.at, w.text);'])
        self.assertIn("surface6::RadioWord::take(line, text)", driver)

    def test_a_sleep_in_every_order(self):
        """The radio goes off and comes back, whoever is late and whoever is first: the real switch of the component and of the driver (nap.cpp)."""
        component = ROOT / "build/ath12k/src/src"
        if not (component / "nw_mainline.c").is_file():
            self.skipTest("the Wi-Fi component is not here")
        main, control = (component / "nw_mainline.c").read_text(), (component / "nw_cfg80211_control.c").read_text()
        air, driver = ((ROOT / "drivers/wifi" / name).read_text() for name in ("X1EApple80211.cpp", "X1EWifi.cpp"))
        def body(text, head):
            self.assertEqual(text.count("\n" + head), 1, head)
            return head + text.split("\n" + head, 1)[1].split("\n}\n", 1)[0] + "\n}\n"
        step = main[main.index("  bool power_pending, power_enabled; unsigned power_revision;"):main.index("  struct net_device *scan_dev = nw_cfg80211_primary();")]
        with tempfile.TemporaryDirectory() as tmp:
            (Path(tmp) / "component.inc").write_text(body(control, "int nw_cfg80211_set_power(int enabled) {") + body(main, "static void clear_connection(unsigned state) {")
                .replace("status.state = state;", "status.state = decltype(status.state)(state);") + body(main, "void nw_wifi_power(int enabled) {") + "static void component_step() {\n" + step + "}\n")
            ours = body(air, "void power_to(bool on)\n{") + body(air, 'extern "C" int x1e_a80211_sleep(void)\n{') + body(air, 'extern "C" bool x1e_a80211_back(void)\n{')
            (Path(tmp) / "driver.inc").write_text(ours)
            subprocess.run(["clang++", "-std=c++17", "-O1", "-DSURFACE_2076", "-Wall", "-Wextra", "-Werror", "-Wno-unused-variable", "-Wno-unused-but-set-variable", "-fsanitize=address,undefined",
                            "-fno-sanitize-recover=all", "-I", tmp, "-I", component.parent / "include", ROOT / "tests/wifi/nap.cpp", "-o", Path(tmp) / "nap"], check=True)
            print(subprocess.run([Path(tmp) / "nap"], check=True, timeout=60, capture_output=True, text=True).stdout, end="")
        # And X1EWifi.cpp does what nap.cpp does in its place.
        sleep = driver[driver.index("static IOReturn radioSleeps("):driver.index("static void radioLook(")]
        self.assertLess(sleep.index("x1e_a80211_sleep()"), sleep.index("gNapSteps.asked()"))
        self.assertIn("if (gNapSteps.woke()) napBack();", sleep)
        self.assertIn("if (gNapSteps.stepped(seen)) napBack();", driver)
        loop = driver[driver.index("const uint64_t stepBegan = nowNs();"):]
        self.assertLess(loop.index("napSeen = gNapSteps.state();"), loop.index("nw_wifi_step()"))
        self.assertLess(loop.index("nw_wifi_step()"), loop.index("radioBeat(napSeen"))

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

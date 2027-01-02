# SPDX-License-Identifier: GPL-2.0-only
"""Build Surface-only MHI objects in the private collection build directory.

The independent Ath12kWifi tree and its common objects stay untouched. Require
the same prepared inputs as the desktop build, including its BHIe probe.
"""
import hashlib
from pathlib import Path
import runpy
import subprocess

PIN = {"boot": "4cc32c9af2312e9651730cff66820e944ab2ac2a2ba1a5a66dba1aca928cb4c2",
       "pm": "b23f86c2b0a39c7eaa5ce616260a00df0515625aa55918d5e1733ab8e35358ff",
       "pci": "8fa3019421b65b983371596f8c2bf7f0ce73797fe2cbdcdddacc175a2261e892",
       "mac": "abb68ec4247b8c5a4f0013381ad10c138a463e2bca1c1ce117c575dd954bc201",
       "core": "a2a0cd02e05ff3b8b24b496289353634d56c9960cf1e1010dfe358440c2b5131",
       "qmi": "0d108d0c48e43c965a5e270897e95923ee2c56f1e2db1c5efc2d0ac038001b0e",
       "nw_mainline": "42e1c2a38e18c16a90c0b2a2a77aa1582934ec855965fc8baacb00231e766604"}


COUNTRY = """/* Surface, 27.3-0.0.2. Until the card is connected every scan makes an interface
 * of its own, and with each interface ath12k has the firmware listen on all
 * channels for the code of the country. A scan of one channel then took 7.2 s
 * on the Surface, and the first one decides when the system joins its network.
 * Now that search goes with a scan of many channels, or while connected, and is
 * not repeated within the ten minutes after which the firmware does it by itself.
 */
static unsigned long surface_11d_began, surface_11d_ended;
static bool surface_11d_running, surface_11d_known;

static bool surface_11d_wanted(int channels, bool connected)
{
	if (surface_11d_known &&
	    time_before(jiffies, surface_11d_ended + msecs_to_jiffies(ATH12K_SCAN_11D_INTERVAL)))
		return false;
	return connected || channels > 8;
}

static void surface_11d_stopped(struct ath12k *ar)
{
	/* It has an answer, or had the time for all channels. */
	if (surface_11d_running &&
	    (ar->state_11d == ATH12K_11D_IDLE ||
	     time_after(jiffies, surface_11d_began + msecs_to_jiffies(5000)))) {
		surface_11d_known = true;
		surface_11d_ended = jiffies;
	}
	surface_11d_running = false;
}

"""


# The way in for the board. What follows the firmware's own answer (ath12k_reg_11d_new_cc_event) follows this one too: the same work sends
# the country to the firmware, and its new list of channels comes back as an event.
NATION = """static struct ath12k *surface_country_radio;

/* The access points around have named the country (WifiCountry.h). From the
 * worker, while there is no connection.
 */
int surface_wifi_country(const char *code)
{
	struct ath12k *ar = surface_country_radio;
	struct ath12k_base *ab = ar ? ar->ab : NULL;

	if (!ab || ar->regdom_set_by_user || !ab->hw_params->current_cc_support)
		return -ENODEV;
	if (surface_11d_running)
		return -EBUSY;

	spin_lock_bh(&ab->base_lock);
	ab->new_alpha2[0] = code[0];
	ab->new_alpha2[1] = code[1];
	spin_unlock_bh(&ab->base_lock);
	ar->ah->regd_updated = false;
	queue_work(ab->workqueue, &ab->update_11d_work);

	/* Known now, as after a search of the firmware. */
	surface_11d_known = true;
	surface_11d_ended = jiffies;
	return 0;
}

"""


def country(text):
    def change(old, new):
        nonlocal text
        if text.count(old) != 1:
            raise ValueError("unmatched country hook: " + old)
        text = text.replace(old, new)

    change('#include "mac.h"\n', '#include "mac.h"\n#include "MhiPort.h"\n')
    first = text.index("static void ath12k_scan_vdev_clean_work(")
    text = text[:first] + COUNTRY + NATION + text[first:]
    start = "\t\tath12k_mac_11d_scan_start(ar, arvif->vdev_id);\n"
    change(start, """\t{
		surface_country_radio = ar;
		if (surface_11d_wanted(n_channels, arvif->is_started)) {
			ath12k_mac_11d_scan_start(ar, arvif->vdev_id);
			surface_11d_running = ar->state_11d == ATH12K_11D_RUNNING;
			surface_11d_began = jiffies;
			surface_wifi_air(2, 0);
		} else {
			ar->state_11d = ATH12K_11D_IDLE;
			complete(&ar->completed_11d_scan);
			surface_wifi_air(3, 0);
		}
	}
""")
    change("\t\tvdev_id = ar->vdev_id_11d_scan;\n\n\t\tret = ath12k_wmi_send_11d_scan_stop_cmd(ar, vdev_id);",
           "\t\tvdev_id = ar->vdev_id_11d_scan;\n\t\tsurface_11d_stopped(ar);\n\n"
           "\t\tret = ath12k_wmi_send_11d_scan_stop_cmd(ar, vdev_id);")
    change('\tath12k_dbg(ar->ab, ATH12K_DBG_MAC, "mac scan started");\n',
           '\tath12k_dbg(ar->ab, ATH12K_DBG_MAC, "mac scan started");\n\tsurface_wifi_air(0, n_channels);\n')
    done = "\t\tath12k_mac_scan_send_complete(ar, &info);\n\t}\n\n\tar->scan.state = ATH12K_SCAN_IDLE;\n"
    change(done, "\t\tsurface_wifi_air(1, 0);\n" + done)
    return text


SLEEP = """static void ath12k_mac_vif_setup_ps(struct ath12k_link_vif *arvif);

/* Surface, 27.3-1.1.6. mac80211 says by way of the interface that power saving
 * has changed: BSS_CHANGED_PS is one of its BSS_CHANGED_VIF_CFG_FLAGS. ath12k
 * looks for it among the changes of a link, where it never comes (the same in
 * Linux's main line of 2027-01-02). So the firmware was never told, and the
 * radio has not slept in any version before this one.
 */
static void surface_sleep(struct ieee80211_hw *hw, struct ieee80211_vif *vif)
{
	struct ath12k_vif *ahvif = ath12k_vif_to_ahvif(vif);
	unsigned long links = ahvif->links_map;
	struct ath12k_link_vif *arvif;
	u8 link_id;

	for_each_set_bit(link_id, &links, IEEE80211_MLD_MAX_NUM_LINKS) {
		arvif = wiphy_dereference(hw->wiphy, ahvif->link[link_id]);
		if (!arvif || !arvif->ar || !arvif->is_created ||
		    !arvif->ar->ab->hw_params->supports_sta_ps)
			continue;
		ahvif->ps = vif->cfg.ps;
		ath12k_mac_vif_setup_ps(arvif);
	}
}

"""


def sleep(text):
    """For mac.c: the way of the word to the firmware, and how long the radio sleeps."""
    def change(old, new):
        nonlocal text
        if text.count(old) != 1:
            raise ValueError("unmatched sleep hook: " + old)
        text = text.replace(old, new)

    change("void ath12k_mac_op_vif_cfg_changed(struct ieee80211_hw *hw,\n", SLEEP + "void ath12k_mac_op_vif_cfg_changed(struct ieee80211_hw *hw,\n")
    change("\n}\nEXPORT_SYMBOL(ath12k_mac_op_vif_cfg_changed);\n",
           "\n\n\tif (changed & BSS_CHANGED_PS)\n\t\tsurface_sleep(hw, vif);\n}\nEXPORT_SYMBOL(ath12k_mac_op_vif_cfg_changed);\n")
    # As Linux has it since af50baccaa5f of 2026-07-22, but only when the radio is to sleep: it wakes for each DTIM of the access point, and not every half second. 3 is
    # WMI_DTIM_POLICY_STICK there.
    ask = "\t\tret = ath12k_wmi_set_sta_ps_param(ar, arvif->vdev_id, param,\n"
    change(ask, """\t\tret = ath12k_wmi_vdev_set_param_cmd(ar, arvif->vdev_id,
\t\t\t\t\t\t    WMI_VDEV_PARAM_DTIM_POLICY, 3);
\t\tif (ret)
\t\t\tath12k_warn(ar->ab, "failed to set vdev %d stick DTIM policy: %d\\n",
\t\t\t\t    arvif->vdev_id, ret);

""" + ask)
    told = "\tret = ath12k_wmi_pdev_set_ps_mode(ar, arvif->vdev_id, psmode);\n"
    change(told, told + "\tsurface_wifi_air(5, (enable_ps ? 1 : 0) | (ret ? 2 : 0));\n")
    return text


REST = """/* Surface, 27.3-0.9.31. Whether the radio may sleep between packets while it is connected: the access point keeps what comes meanwhile.
 * mac80211 and ath12k do all of it, for each connection anew, once somebody has asked cfg80211 for it. Nobody had, so the receiver was on all the
 * time. Who wants it says so in surface_wifi_wants_rest(); it is done here, with the locks that nl80211 takes for the same. 27.3-1.1.8: each time
 * that the driver's thread comes by, and not every two seconds, for the display does not wait for it. */
static void surface_rest(void)
{
	static int now;
	int on = surface_wifi_wants_rest(), result;
	struct cfg80211_registered_device *rdev;
	struct net_device *dev;

	if (on == now)
		return;
	dev = nw_cfg80211_primary();
	if (!dev)
		return;
	rdev = wiphy_to_rdev(dev->ieee80211_ptr->wiphy);
	if (!rdev->ops->set_power_mgmt)
		return;
	rtnl_lock();
	wiphy_lock(&rdev->wiphy);
	result = rdev->ops->set_power_mgmt(&rdev->wiphy, dev, on, -1);
	if (!result)
		dev->ieee80211_ptr->ps = on;
	wiphy_unlock(&rdev->wiphy);
	rtnl_unlock();
	now = on;
	lx_log(6, "wifi: the radio %s between packets: %d", on ? "sleeps" : "stays awake", result);
}

"""


def rest(text):
    """For src/nw_mainline.c, where the driver's own thread comes by, a part of it every two seconds."""
    for old, new in (('#include "nw_mainline.h"\n', '#include "nw_mainline.h"\n#include "MhiPort.h"\n'),
                     ("static struct work_struct transmit_work;\n", REST + "static struct work_struct transmit_work;\n"),
                     ("    if (dev) channels_snapshot(dev);\n  }\n  nw_mainline_poll();\n",
                      "    if (dev) channels_snapshot(dev);\n    if (dev) surface_wifi_air(4, 0);\n  }\n  surface_rest();\n  nw_mainline_poll();\n")):
        if text.count(old) != 1:
            raise ValueError("unmatched rest hook: " + old)
        text = text.replace(old, new)
    return text


def unit(name, raw):
    if hashlib.sha256(raw).hexdigest() != PIN[name]:
        raise ValueError("unexpected prepared MHI source: " + name)
    text = raw.decode()

    def change(anchor, replacement):
        nonlocal text
        if text.count(anchor) != 1:
            raise ValueError("unmatched MHI hook: " + anchor)
        text = text.replace(anchor, replacement)

    def after(anchor, addition):
        change(anchor, anchor + "\n\t" + addition)

    if name == "nw_mainline":
        return rest(text)
    if name == "mac":
        # The common build patches this file in memory too.
        return sleep(country(runpy.run_path(str(Path(__file__).with_name("ath12k_awdl_restart.py")))["patch"](text)))

    if name in ("pci", "core", "qmi"):
        after('#include "core.h"', '#include "MhiPort.h"')
        if name == "pci":
            reset = "ath12k_pci_sw_reset(ab_pci->ab, true);"
            change(reset, "surface_wifi_pci(M6BeforeReset);\n\t" + reset +
                   "\n\tsurface_wifi_pci(M6AfterReset);")
            after("ath12k_pci_msi_enable(ab_pci);", "surface_wifi_pci(M6MsiOn);")
            # Keep the endpoint from re-entering ASPM L1 on successful bind.
            # The shutdown path still has the saved link control word.
            restore = "ath12k_pci_aspm_restore(ab_pci);"
            if text.count(restore) != 2:
                raise ValueError("unexpected ASPM hooks")
            text = text.replace(restore, "if (ab_pci->ab->hw_rev != ATH12K_HW_WCN7850_HW20)\n\t\t\t" + restore, 1)
        if name == "qmi":
            for call, event in (("ath12k_qmi_request_target_cap(ab)", "M6Target"),
                                ("ath12k_qmi_load_bdf_qmi(ab, ATH12K_QMI_BDF_TYPE_REGDB)", "M6Regulatory"),
                                ("ath12k_qmi_load_bdf_qmi(ab, ATH12K_QMI_BDF_TYPE_ELF)", "M6BoardSent")):
                after("ret = " + call + ";", "surface_wifi_board(" + event +
                      ", ab->qmi.target.chip_id, ab->qmi.target.board_id, ret);")
        if name == "core":
            # This Surface's hardware RF input is stuck low. Keep software
            # power and regulatory control. Do not register a bogus RF GPIO.
            anchor = "if (ath12k_acpi_get_disable_rfkill(ab))"
            change(anchor, """if (ab->hw_rev == ATH12K_HW_WCN7850_HW20) {
        surface_wifi_board(M6RadioSwitch, 0, 0, 0);
        return 0;
    }
    """ + anchor)
            start = text.index("int ath12k_core_fetch_bdf(")
            end = text.index("int ath12k_core_fetch_regdb(", start)
            part = text[start:end]
            match = "if (!ret)\n\t\tgoto success;"
            if part.count(match) != 2:
                raise ValueError("unexpected board selection")
            for event in ("M6BoardExact", "M6BoardDefault"):
                part = part.replace(match, "if (!ret) {\n\t\tsurface_wifi_board(" + event +
                                    ", 0, 0, 0);\n\t\tgoto success;\n\t}", 1)
            # Only on lookup miss for the measured generic tuple. Never replace
            # an exact hit or retry a rejected QMI upload with another board.
            key = "bd_api = 1;"
            if part.count(key) != 1:
                raise ValueError("unexpected API1 fallback")
            part = part.replace(key, """if ((ret == -ENODATA || ret == -ENOENT) &&
        ab->hw_rev == ATH12K_HW_WCN7850_HW20 &&
        ab->id.vendor == 0x17cb && ab->id.device == 0x1107 &&
        ab->id.subsystem_vendor == 0x17cb && ab->id.subsystem_device == 0x1107 &&
        ab->qmi.target.chip_id == 2 && ab->qmi.target.board_id == 255) {
        char reference[] = "bus=pci,vendor=17cb,device=1107,subsystem-vendor=17cb,"
                           "subsystem-device=3378,qmi-chip-id=2,qmi-board-id=255";
        ret = ath12k_core_fetch_board_data_api_n(ab, bd, reference, ATH12K_BD_IE_BOARD,
                  ATH12K_BD_IE_BOARD_NAME, ATH12K_BD_IE_BOARD_DATA);
        if (!ret) {
            surface_wifi_board(M6BoardReference, 0, 0, 0);
            goto success;
        }
    }
    bd_api = 1;""")
            old = "ret = ath12k_core_fetch_board_data_api_1(ab, bd, ATH12K_DEFAULT_BOARD_FILE);"
            change(text[start:end], part)
            after(old, "surface_wifi_board(ret ? M6BoardMissing : M6BoardLegacy, 0, 0, ret);")
        return text

    after('#include "internal.h"', '#include "surface_mhi_port.h"')
    if name == "pm":
        change("int ret = mhi_async_power_up(mhi_cntrl);",
               """int ret = surface_mhi_limits(mhi_cntrl);
    surface_note(mhi_cntrl, M6PowerOn, ret);
    if (ret) return ret;
    ret = mhi_async_power_up(mhi_cntrl);
    surface_note(mhi_cntrl, M6Reset, ret);""")
        after("ret = (MHI_IN_MISSION_MODE(mhi_cntrl->ee)) ? 0 : -ETIMEDOUT;",
              "surface_note(mhi_cntrl, M6Mission, ret);")
        after("ret = mhi_init_mmio(mhi_cntrl);", "if (!ret) surface_wifi_pci(M6ReadyMmio);")
        return text

    # Move context setup to the common path for both firmware sources.
    change("{ extern void nw_mhi_pre_load(struct mhi_controller *); nw_mhi_pre_load(mhi_cntrl); }", "")
    after("ret = request_firmware(&firmware, fw_name, dev);", "surface_note(mhi_cntrl, M6File, ret);")
    after("skip_req_fw:", """ret = surface_mhi_settle();
    surface_note(mhi_cntrl, M6BootRom, ret);
    if (!ret) {
        ret = surface_host_contexts(mhi_cntrl);
        /* READY in pm.c owns MMIO setup. Do not expose runtime ranges to the ROM. */
        surface_note(mhi_cntrl, M6Contexts, ret);
    }
    if (ret) {
        release_firmware(firmware);
        goto error_fw_load;
    }""")
    after("mhi_write_reg(mhi_cntrl, base, BHI_IMGSIZE, mhi_buf->len);",
          """ret = surface_image_registers(mhi_cntrl);
    if (ret) {
        read_unlock_bh(pm_lock);
        surface_note(mhi_cntrl, M6BhiSubmit, ret);
        return ret;
    }""")
    # Validate before even programming a TX address. The receive/dump
    # buffers are device-owned and are never interpreted as a TX image.
    for vector, kind in enumerate(("bhi", "bhie")):
        start = text.index("static int mhi_fw_load_" + kind + "(")
        at = text.index("read_lock_bh(pm_lock);", start)
        code = ("ret = surface_mhi_sync(mhi_buf->buf, mhi_buf->dma_addr, mhi_buf->len, "
                + str(vector) + ");\n\tsurface_note(mhi_cntrl, "
                + ("M6Vector" if vector else "M6BhiBuffer") + ", ret);\n\tif (ret) return ret;\n\t")
        text = text[:at] + code + text[at:]
        anchor = "BHIE_TXVECDB_OFFS," if vector else "BHI_IMGTXDB, session_id);"
        at = text.index("read_unlock_bh(pm_lock);", text.index(anchor, start))
        at += len("read_unlock_bh(pm_lock);")
        text = text[:at] + ("\n\tsurface_note(mhi_cntrl, M6BhieSubmit, ret);" if vector else
                            "\n\tsurface_note(mhi_cntrl, M6BhiSubmit, 0);") + text[at:]
        # Capture the actual wait result before cleanup can clear the registers.
        pos = text.index("msecs_to_jiffies(mhi_cntrl->timeout_ms));", at)
        pos = text.index(";", pos) + 1
        text = text[:pos] + ("\n\tsurface_reply(mhi_cntrl, " + str(vector) +
                            ", ret, tx_status);") + text[pos:]
        start = text.index("static int mhi_fw_load_" + kind + "(")
        at = text.index("u32 tx_status,", start)
        text = text[:at] + text[at:].replace("u32 tx_status,", "u32 tx_status = 0,", 1)
    after("ret = mhi_ready_state_transition(mhi_cntrl);", "surface_note(mhi_cntrl, M6Ready, ret);")
    return text


def build(output, objects):
    script = Path(__file__).resolve()
    recipe = runpy.run_path(str(script.with_name("build-ath12k-objs.py")))
    result = list(objects)
    for name in PIN:
        tree = "src/" if name == "nw_mainline" else "mhi:" if name in ("pm", "boot") else "ath12k:"
        src, original, flags = recipe["job"](tree + name + ".c")
        if result.count(str(original)) != 1:
            raise ValueError("expected one common object: " + name)
        obj = output / original.name
        subprocess.run([recipe["CLANG"], "-c", *flags, *recipe["FLAGS"],
                        "-I", str(script.parent),
                        "-Werror=implicit-function-declaration", "-x", "c", "-", "-o", str(obj)],
                       input=unit(name, src.read_bytes()), text=True, check=True, cwd=recipe["SRC"])
        result[result.index(str(original))] = str(obj)
    return result

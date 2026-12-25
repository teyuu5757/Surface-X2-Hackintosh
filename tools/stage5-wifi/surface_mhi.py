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
       "core": "a2a0cd02e05ff3b8b24b496289353634d56c9960cf1e1010dfe358440c2b5131",
       "qmi": "0d108d0c48e43c965a5e270897e95923ee2c56f1e2db1c5efc2d0ac038001b0e"}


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
        tree = "mhi" if name in ("pm", "boot") else "ath12k"
        src, original, flags = recipe["job"](tree + ":" + name + ".c")
        if result.count(str(original)) != 1:
            raise ValueError("expected one common MHI object: " + name)
        obj = output / original.name
        subprocess.run([recipe["CLANG"], "-c", *flags, *recipe["FLAGS"],
                        "-I", str(script.parent), "-I", str(script.parents[1] / "surface-m6"),
                        "-Werror=implicit-function-declaration", "-x", "c", "-", "-o", str(obj)],
                       input=unit(name, src.read_bytes()), text=True, check=True, cwd=recipe["SRC"])
        result[result.index(str(original))] = str(obj)
    return result

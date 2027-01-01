#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
"""Decode an M7 r1–r30 or rc1–rc32 journal, or one of a version (27.3-0.0.1 and later). A completed CP readback never implies Metal support."""
import argparse
import json
import os
from pathlib import Path
import re
import runpy
import stat

PROBE = runpy.run_path(str(Path(__file__).with_name("probe.py")))
STAGES = ("no-checkpoint evidence payload allocation command-db power clocks ownership "
          "mapping firmware hfi-ready performance bandwidth core start vote graphics "
          "engine ring fill readback cleanup complete").split()
AIR_FIELDS = ("event reader function constants raster depth format blend multi "
              "vdata vparse vlower fdata fparse flower setup publish eligible special packed "
              "passreject deferred opreject drawreject retry")
PIPE_FIELDS = "event nofs dsdecl mrtdecl masked srgb floatfmt otherfmt dsactive rtactive attachment loaded replayed queued queueok busy partial"
ROUTE_FIELDS = ("event thin fat wrapped nodata noair badlib noentry wrongstage duplicate badrange badhash badbc vs fs halfps "
                "narrowps badtarget badshape badview texture sampler matrix indices vertex fragment readback mixed instance badattr source packed8 halfok")
DETAIL_FIELDS = "event typed vector unset badtype ctor flow op args inline shared mirror direct private unbound bounds nomap stride fetch blit run replay barrier limit halfrg gamma rgb10 zeromask otherrt unsupported inactive indexed vertexid"
MASK_FIELDS = "event rt0 rt1 rt2 rt3 rt4 rt5 rt6 rt7 fc0 fc1 fc2 fc3 vslot fslot barrier rejects"
PATH_FIELDS = "event src priv ios directok directfail rows stage stageok timeout layout lock unsupportedread pitch otherread simplified phi uniform branch select half vflow fflow vop fop ready mixedok hazard pending split replay blits appblits"
OUT_FIELDS = "event dest private shared surface direct directfail denied queued retired cmderr alloc encode end cap forward load chain block late fence alias discard switch multi fold flag cmp varying opaque limit intrinsic arith"
EXEC_FIELDS = "event stack promote inline prune table vid arm missing mip array multi volume depth level slice stored split order wait ready frozen hazard load sample local call math mem cast phi complex other"
WHY_FIELDS = "event fcinit fcmeta fctype fcstore fcguard fclimit fcok fcbad read gather sample math cast clamp half other extra ignored mip plane size store alias load snapshot untracked buffer ordered deferred busy storeok replay"
CACHE29 = "cold0 hot0 after0 cold1 hot1 after1 resident method".split()
PASS_FIELDS = "event probe wait slow timeout cmderror mismatch ok nodraw mrt slot1 slot2 splitdraw splitok mask zero declared larger smaller passive depthtest depthpass depthfail stencil dsstore fetched history fresh unknown clear auxoutput translate replay"
FIELDS = {
    "auditws": "event available render compute blit offered completed failed nopixels compatdraw drawerr cpuread cpuwrite convert bridge loadfail samplefail private external view opaque writer busy other alpha floatsdr shadow blur dispatch dispatcherr copy copyerr mipmap miperr gpublit forwarded skipped",
    "passws": PASS_FIELDS, "passapp": PASS_FIELDS,
    "whyws": WHY_FIELDS, "whyapp": WHY_FIELDS,
    "cache": "event tests control stale other proven trialus cached cleaned checked refused",
    "execws": EXEC_FIELDS, "execapp": EXEC_FIELDS,
    "pin": "event samples segments holdus mapus cleanus syncus maxmap maxclean",
    "outws": OUT_FIELDS, "outapp": OUT_FIELDS,
    "pathws": PATH_FIELDS, "pathapp": PATH_FIELDS,
    "masksws": MASK_FIELDS, "masksapp": MASK_FIELDS,
    "detailws": DETAIL_FIELDS, "detailapp": DETAIL_FIELDS,
    "routews": ROUTE_FIELDS, "routeapp": ROUTE_FIELDS,
    "pipews": PIPE_FIELDS, "pipeapp": PIPE_FIELDS,
    "airws": AIR_FIELDS, "airapp": AIR_FIELDS,
    "boot": "rev session evidence display args gmu sqe aqe",
    "wake": "round ticket oldfw oldhfi held off quiet accepted retained fresh",
    "shader": ("event issued wsok appok textured over gpuus targetbytes "
               "wps wvs wfs wstate wbound wbusy wcommit wskip aps avs afs astate abound abusy acommit askip"),
    "direct": "event passes loads fills images stores movedbytes keptkib gpuus checked bad off rescued denied reasons chains chained same single",
    "apps": ("event cr id0 id1 id2 hits0 slot0 smr0 route0 cbar0 aux0 ctl0 fsr0 leaves0 error0 "
             "hits1 slot1 smr1 route1 cbar1 aux1 ctl1 fsr1 leaves1 error1"),
    "nested": ("event cb0 attr0 aux0 ctl0 fault0 tcr0 s10 walk0 bytes0 why0 denied0 level0 "
               "cb1 attr1 aux1 ctl1 fault1 tcr1 s11 walk1 bytes1 why1 denied1 level1"),
    "mixer": "event active bg0 bg1 used0 used1 src0 src1 mode stage pipes",
    "final": "event asked draws flips checked checkus drawus",
    "backing": ("event bgra linear tiled other small pitch unknown plain plane tile eligible "
                "nomatch nomap replaced expired promoted render indices six"),
    "flip": "event posted latched abandoned pending waitus postus",
    "blit": "event attempt mask status mismatch waitms",
    "beam": "event prior after attempt status total lines wraps frames stride unpack left right mixer mixerr offset",
    "service": ("event ticks end checked firstus inactive shape backing store multi resource busy "
                "encoded retries completed"),
    # rc6: the native route of GpuNative.h, after each service record.
    "kmd": ("event state writes miss maps unmaps pages submits done calls us peak fail rp wp status irq global "
            "pipehw pipeirq ib1 ib1left ib2 ib2left protect seq stamp bv end"),
    # rc22: how far the client is ahead of the GPU, frames queued behind their rendering, the row of the frequency table.
    "async": ("event flying submitus gapus waits waitus noroom queued deferred held swapus scanus lagged late busyus snoopoff "
              "level votes votefails heat mostheat heatbad ms1 ms2 ms3 ms4 ms5 ms6"),
    "heat": "step version control now us",
    # rc23: the applications beside WindowServer, each that has drawn, and a submission that did not end.
    "tasks": "event opens now peak full early turns submits done us own lent refused",
    "task": "event place pid n0 n1 n2 n3 n4 submits done us peak own lent refused",
    # rc24: every two seconds, and what is slow, late or lost at once.
    "beat": "why at ms done submits flips apps scan next level fail who taken of rp wp seq stamp end",
    # rc25: waits of the display's thread and of submissions, and each of 20 ms or more by the clock of SurfaceDrag.
    "wait": "event ordered orderus ordermost overdue held heldus heldmost queueus queuemost rode",
    "pace": "event locked rebased period total start motions gap2 gap6 gap12 gap20 gap50 alone joined aged ageus agemost slow early earlyline taken takenline ticklate tickmost turnlate turnmost",
    "timing": "cfg hsync vperiod vpulse vstart vend avstart avend hctl ahctl cfg2 dhctl format fetch",
    "stall": "n at kind who us submits",
    "pagefault": "event count many who high low syn latewho latehigh latelow latesyn",
    "lost": "event who taken of high low words us flying level status1 gfx br bv misc",
    "pipes": "event br1h br1 br1left br2h br2 br2left bv1h bv1 bv1left bv2h bv2 bv2left",
    "window": ("event stores matched zerocopy wsclear wsdraw passes surfaces screens loads clears "
               "mixed deferred shaders indexed otherfmt"),
    "source": "event imported check direct staged reject pinus unpinus verifyus unmapped",
    "handoff": "event snapshot low cover clockmask counter checks attempts enabled",
    "dpu": ("event revision proof room sids walk layout fmt route reason moves hidden restored lost "
            "targets flips latchus"),
    "native": "event draws clears drawtest drawack nativeus fetchus diffus packus",
    "panel": "event mapped published erases traffic panelus checkfill checkcopy cmdack",
    "work": ("event round partial unchanged framebytes blends blendbytes softcursor copies fills "
             "blitus legacyrender legacycompute legacyblit stageus frameus blendus publishus wallus peakus"),
    "access": ("event hello wshello polls live closes requests replies checks errors rc cursor cold "
               "conflict invalid rotated failed"),
    "stream": ("event begin tail count ready opened ws probe returned uploads frames busy bytes dirty "
               "us peak job err bad rp wp marker rb seen wraps cpu"),
    "triangle": "done abi compile build vs fs ib reloc attrs br bv covered background",
    "gate": "initial frames seconds updates enabled",
    # rc17: what the worker waited for on the native route, and why it left without starting the GPU.
    "early": "lit asks waited",
    # rc29: the GPU started alone, without a lit display and a volume for its journal; the parts of
    # its check in microseconds; and the display's own scanout, once it was lit.
    "order": "alone slots reason console at",
    "startup": "steps draw prepare fill copy read console disk",
    "upper": "g7 g8 g9 d7 d8 d9",
    "acd": "use why reached steps waited read us",
    # 27.3-0.0.16: whether this start takes the GPU's other route, then because of a note, which was read and used up.
    "other": "wanted",
    "adaptive": "state acks levels",
    "ladder": "why adaptive proven trying ceiling level error at",
    "attach": "try route reason same us at unsettled",
    # rc32: what the display's driver counts of itself.
    "screen": "event frames mean peak slow ticks layers compressed empty reused lit unlit",
    "leave": "why",
    "step": "step stage us reg value idle hfi ack error",
    "desktop": "frames mean_us peak_us over16 cpu",
    "votes": "phase keys gfx cx",
    "power": "initial pll fail last scm slices chip gmem fw gx",
    "iommu": "cr id0 id1 id2 pages tables bind reject fsr gfsr",
    "route": "index smr s2cr control",
    "clocks": "on indirect cb0 cb1 xo0 xo1 rs0 rs1 hub lock gmu_cfg failed_value undo",
    "micro": "sub available scm_status fuses armed boot_result hfi_result ao index_log ready",
    "queue": "count reason echo wait_us txr txw rxr rxw",
    "reply": "stage id request wait_us txr txw rxr rxw reason raw",
    "engine": ("stage event phase el mode region control switch sqe_ctl rb_ctl rptr wptr "
               "irq fault busy"),
    "layer": "attempts presented stale skipped ccu",
    "pointer": "plane swaps mapped clears failures moves captures shown cpu waited",
    "recovery": "op planned confirmed path",
    "cache8": "uche cche ways aperture prior limit rejected raster_error",
    "raster": ("stage op index done why begin end token seen mark us rp wp busy irq global pipe "
               "hw sqe checked errors guards changed at want got"),
    "drain": ("stage event path why us sqe0 sqe1 idle client arbiter clear counter gx_off "
              "rpmh ao_busy stable reset mismatch routes sync banks undo"),
    "render": ("phase init tail pre_rptr pre_wptr mask secure sqe_state busy rptr wptr seen "
               "checked bad guard fence_guard first last_pixel"),
    "armed": "fw prior_ao table reset",
    "pages": "privileged shared cache dummy debug hfi_attrs ring",
    "trap": "stage bank fsr syn valid far_hi far_lo sid attrs",
    "fault": "gfx_fsr gmu_fsr gfx_syn gmu_syn controls",
    "shutdown": "cp slumber halt released",
    "result": "stop restore rptr wptr cookie seen bad cm3 cp irq elapsed pass",
}
FIELDS["raster8"] = FIELDS["raster"] + " rb zero poison opaque mid endpx limit"
HEX = set(("rc marker compile build br bv uche cche ways aperture prior limit rejected rb mid endpx "
           "session evidence reg value idle hfi ack error keys gfx cx initial pll fail last "
           "slices chip fw gx cr id0 id1 id2 fsr gfsr smr s2cr control cookie seen cm3 cp irq "
           "scm_status fuses boot_result hfi_result ao index_log echo prior_ao table reset "
           "gfx_fsr gmu_fsr gfx_syn gmu_syn cache dummy debug hfi_attrs ring syn "
           "far_hi far_lo sid attrs request mask sqe_state busy first last_pixel "
           "mode region control sqe_ctl rb_ctl fault sqe0 sqe1 client arbiter clear counter "
           "gx_off rpmh ao_busy mismatch routes sync banks ccu token global pipe hw sqe want got gxreq gxinit gxack gxclear "
           # rc21: the votes of the rows of the table of operating points.
           "g2 g3 g4 g5 g6 d1 d2 d3 d4 d5 d6").split() + FIELDS["clocks"].split())
LIMIT = 512 * 1024
# Journal revisions stay numeric. Release candidates and versions only name the files.
RELEASE = {31: "rc1", 32: "rc2", 33: "rc3", 34: "rc4", 35: "rc5", 36: "rc6", 37: "rc7", 38: "rc8", 39: "rc9", 40: "rc10", 41: "rc11", 42: "rc12", 43: "rc13", 44: "rc14", 45: "rc15", 46: "rc16", 47: "rc17", 48: "rc18", 49: "rc19", 50: "rc20", 51: "rc21", 52: "rc22", 53: "rc23", 54: "rc24", 55: "rc25", 56: "rc26", 57: "rc27", 58: "rc28", 59: "rc29", 60: "rc30", 61: "rc31", 62: "rc32",
           63: "27.3-0.0.1", 64: "27.3-0.0.2", 65: "27.3-0.0.3", 66: "27.3-0.0.4", 67: "27.3-0.0.5", 68: "27.3-0.0.6", 69: "27.3-0.0.7", 70: "27.3-0.0.8", 71: "27.3-0.0.9",
           72: "27.3-0.0.10", 73: "27.3-0.0.11", 74: "27.3-0.0.12", 75: "27.3-0.0.13", 76: "27.3-0.0.14", 77: "27.3-0.0.15", 78: "27.3-0.0.16", 79: "27.3-0.0.17", 80: "27.3-0.0.18", 81: "27.3-0.0.19", 82: "27.3-0.0.20", 83: "27.3-0.0.21", 84: "27.3-0.0.22", 85: "27.3-0.0.23"}
BOOT_TAGS = {1: 0x2700231b, 2: 0x2701231b, 3: 0x2702231b, 4: 0x2703231b,
             5: 0x2704235b, 6: 0x2705235b, 7: 0x2706235b, 8: 0x2707235b, 9: 0x2708235b,
             10: 0x2709235b, 11: 0x270a235b, 12: 0x270b235b, 13: 0x270c235b, 14: 0x270d235b, 15: 0x270e235b, 16: 0x270f235b, 17: 0x2710235b, 18: 0x2711235b, 19: 0x2712235b, 20: 0x2713235b, 21: 0x2714235b, 22: 0x2715235b, 23: 0x2716235b, 24: 0x2717235b, 25: 0x2718235b, 26: 0x2719235b, 27: 0x271a235b, 28: 0x271b235b, 29: 0x271c235b, 30: 0x271d235b, 31: 0x271e235b, 32: 0x271f235b, 33: 0x2720235b, 34: 0x2721235b, 35: 0x2722235b, 36: 0x2723235b, 37: 0x2724235b, 38: 0x2725235b, 39: 0x2726235b, 40: 0x2727235b, 41: 0x2728235b, 42: 0x2729235b, 43: 0x272a235b, 44: 0x272b235b, 45: 0x272c235b, 46: 0x272d235b, 47: 0x272e235b, 48: 0x272f235b, 49: 0x2730235b, 50: 0x2731235b, 51: 0x2732235b, 52: 0x2733235b, 53: 0x2734235b, 54: 0x2735235b, 55: 0x2736235b, 56: 0x2737235b, 57: 0x2738235b, 58: 0x2739235b, 59: 0x273a235b, 60: 0x273b235b, 61: 0x273c235b, 62: 0x273d235b, 63: 0x273e235b, 64: 0x273f235b, 65: 0x2740235b, 66: 0x2741235b, 67: 0x2742235b, 68: 0x2743235b, 69: 0x2744235b, 70: 0x2745235b, 71: 0x2746235b,
             72: 0x2747235b, 73: 0x2748235b, 74: 0x2749235b, 75: 0x274a235b, 76: 0x274b235b, 77: 0x274c235b, 78: 0x274d235b, 79: 0x274e235b, 80: 0x274f235b, 81: 0x2750235b, 82: 0x2751235b, 83: 0x2752235b, 84: 0x2753235b, 85: 0x2754235b}
DRAIN_EVENTS = ("ring", "bus", "slumber", "reset", "restore")
DRAIN_ERRORS = ("none sqe-halt gmu-idle bus-in-use client-ack arbiter-ack bus-release counter "
                "sleep-reply ao-busy gx-live cm3-reset controls detach unwire clocks device-fault "
                "gx-halt gx-release").split()
RENDER_PHASES = ("not-started inspect bus-ready program start-cp init-ring init-idle check-target "
                 "submit-fill fence-wait fill-idle compare verified mode-check mode-readback").split()
CP_EVENTS = ("entry", "configured", "init-idle", "mode-readback", "before-fill", "readback", "before-stop")
COMMANDS = ((15, 17), (3, 160), (14, 2), (10, 1), (30, 4), (33, 3))
# rc21: the table of operating points has a row for each of these the command database has a corner for
# (GpuProtocol.h, Votes::points: kHz, RPMh level, peak kB/s), and the GMU is asked for the third (572 MHz) or the last below it.
VOTES21 = "rows khz bw g2 g3 g4 g5 g6 d1 d2 d3 d4 d5 d6".split()
GPU_POINTS = ((310000, 56, 2136719), (410000, 64, 6074219), (572000, 128, 12449219),
              (760000, 192, 12449219), (820000, 224, 16500000), (915000, 256, 16500000),
              # 27.3-0.0.4
              (1070000, 320, 16500000), (1185000, 384, 16500000), (1350000, 416, 18597657))
# rc21 to 27.3-0.0.3 had six of them.
def gpu_rows(rev):
    return 9 if rev >= 66 else 6
ASYNC66 = "ms7 ms8 ms9 power steps".split()


def votes_record(values, rev):
    """rc21: the rows of the table, what was voted for, and each row's votes."""
    if ("rows" in values) != (rev >= 51):
        raise ValueError("unexpected votes record")
    if rev < 51:
        return
    v, n = values, values["rows"]
    if n > gpu_rows(rev) or bool(n) != (v["phase"] >= 4):
        raise ValueError("invalid table of operating points")
    kbps = sorted({p[2] for p in GPU_POINTS[:n]})
    voted = min(n, 3)
    if n and (v["khz"] != GPU_POINTS[voted-1][0] or v["bw"] != 1+kbps.index(GPU_POINTS[voted-1][2])):
        raise ValueError("vote not for the operating point of this revision")
    if not n and (v["khz"] or v["bw"]):
        raise ValueError("vote without a table")
    for i in range(1, 7):
        gx, dep = v["gfx" if i == 1 else f"g{i}"], v[f"d{i}"]
        if i > n:
            if (gx and i > 1) or dep:
                raise ValueError("votes beyond the table")
            continue
        # The GX vote names its corner, at or above the level asked for; the dependency vote has its fixed bits.
        if gx >> 16 < GPU_POINTS[i-1][1] or not gx & 255 or dep & 0xff != 0xff or dep >> 26 != 3 or (dep >> 14 & 63) != 63:
            raise ValueError("invalid operating point vote")
FSR_FORMAT = 0x600
R3_PAGES = dict(privileged=1031, shared=72, cache=0xe03, dummy=0xe03, debug=0xe03,
                hfi_attrs=0xe43, ring=0xe43)
CLOCK_REGISTERS = {
    0x100004: "GCC_GPU_CFG_AHB", 0x9080: "CX_GDSC", 0x93a4: "CB", 0x9008: "CXO_AON",
    0x9004: "RSCC_XO_AON", 0x100024: "GCC_GPU_GPLL0", 0x90bc: "AHB", 0x90e4: "CXO",
    0x100010: "GCC_GPU_GEMNOC_GFX", 0x90e8: "HUB_CX_INT", 0x93e8: "RSCC_HUB_AON",
    0x7000: "GPU_SMMU_VOTE", 0x90d4: "CX_GMU", 0x9318: "GMU_CMD", 0x931c: "GMU_CFG",
    0x93f0: "HUB_CMD", 0x93f4: "HUB_CFG", 0x0: "PLL0_MODE", 0x4: "PLL0_OPMODE",
}
MICRO = ("not-started", "ownership", "reset", "load", "version", "configuration",
         "boot", "hfi-init", "messaging", "graphics-request", "graphics-power")
REASONS = ("none", "invalid-command-queue", "invalid-response-queue", "response-length",
           "firmware-error", "ack-type", "ack-sequence", "ack-error", "hardware-fault", "timeout")


def read_log(path):
    fd = os.open(path, os.O_RDONLY | os.O_NONBLOCK | os.O_NOFOLLOW)
    with os.fdopen(fd, "rb") as f:
        st = os.fstat(fd)
        if not stat.S_ISREG(st.st_mode) or st.st_size > LIMIT:
            raise ValueError("invalid journal type or size")
        data = f.read(LIMIT+1)
        if len(data) != st.st_size:
            raise ValueError("journal changed during read")
        return data


BUS22 = "order prepower prereq preack postreq postack".split()
BUS21 = "gxreq gxinit gxack gxclear prime latch".split()
BUS20 = "req initialack redrive beforedrop afterack heldus".split()


def parse(line):
    parts = line.split(" ")
    if len(parts) < 3 or parts[0] != "M7":
        raise ValueError("invalid journal prefix")
    if parts[1] == "turnip":
        raise ValueError("this start took the GPU's other route: read it with diagnostics/turnip_report.py")
    kind = "step" if parts[1].startswith("step=") else parts[1]
    names = FIELDS.get(kind, "").split()
    fields = parts[1 if kind == "step" else 2:]
    if kind == "cache" and len(fields)==len(names)+len(CACHE29):
        names.extend(CACHE29)
    if kind == "shader" and len(fields) in (len(names)+1, len(names)+4):
        names.extend(["program", "batch", "yield", "copykib"][:len(fields)-len(names)])
    if kind == "other" and len(fields) == len(names)+2:
        names.extend(["read", "used"])
    if kind == "service" and len(fields) == len(names)+1:
        names.append("quiet")
    # rc3: the least kernel stack left on the worker and in draw requests.
    if kind == "service" and len(fields) == len(names)+3:
        names.extend(["quiet", "stack", "caller"])
    # rc7: which stages of the opening are done, and the parts of a frame.
    if kind == "votes" and len(fields) == len(names)+len(VOTES21):
        names.extend(VOTES21)
    # 27.3-0.0.4: three more rows, and how much power may be used.
    if kind == "async" and len(fields) == len(names)+len(ASYNC66):
        names.extend(ASYNC66)
    if kind == "kmd" and len(fields) == len(names)+2:
        names.extend(["stages", "parts"])
    # rc9: what the layout and colour cache registers held before stages 10 and 11.
    if kind == "kmd" and len(fields) == len(names)+9:
        names.extend(["stages", "parts"]+NATIVE_BEFORE)
    # rc10: and what they read back after they were written.
    if kind == "kmd" and len(fields) == len(names)+16:
        names.extend(["stages", "parts"]+NATIVE_BEFORE+NATIVE_AFTER)
    # rc14: how the client may borrow pages, and what was borrowed, cleaned and mapped through the caches.
    if kind == "kmd" and len(fields) == len(names)+20:
        names.extend(["stages", "parts"]+NATIVE_BEFORE+NATIVE_AFTER+NATIVE_BORROW)
    # rc15: whether the boot put WindowServer on the native route, whether it is the client, clients admitted, most pages.
    if kind == "kmd" and len(fields) == len(names)+24:
        names.extend(["stages", "parts"]+NATIVE_BEFORE+NATIVE_AFTER+NATIVE_BORROW+NATIVE_ROUTE)
    if kind == "kmd" and len(fields) == len(names)+25:
        names.extend(["stages", "parts"]+NATIVE_BEFORE+NATIVE_AFTER+NATIVE_BORROW+NATIVE_ROUTE+NATIVE_ASKS)
    if kind == "kmd" and len(fields) == len(names)+31:
        names.extend(["stages", "parts"]+NATIVE_BEFORE+NATIVE_AFTER+NATIVE_BORROW+NATIVE_ROUTE+NATIVE_ASKS+NATIVE_HOLDS)
    if kind == "gate" and len(fields) == len(names)+2:
        names.extend(["entry", "low"])
    # rc16: the service started without waiting for the desktop (the native route).
    if kind == "gate" and len(fields) == len(names)+3:
        names.extend(["entry", "low", "early"])
    # rc18: the display's raw power values (Broker::power) with what the worker waited for, and with why it left.
    # rc30: when the service started, and whether every line went to the screen too.
    if kind == "order" and len(fields) == len(names)+2:
        names.extend(["began", "echo"])
    if kind in ("early", "leave") and len(fields) == len(names)+1:
        names.append("power")
    if kind == "drain" and len(fields) == len(names)+len(BUS20+BUS21+BUS22):
        names.extend(BUS20+BUS21+BUS22)
    elif kind == "drain" and len(fields) == len(names)+len(BUS20)+len(BUS21):
        names.extend(BUS20+BUS21)
    elif kind == "drain" and len(fields) == len(names)+len(BUS20):
        names.extend(BUS20)
    if not names or len(names) != len(fields):
        raise ValueError("invalid journal layout")
    values = {}
    for name, token in zip(names, fields):
        key, sep, raw = token.partition("=")
        if name == "raw" and key == name and sep:
            if raw == "-":
                values[name] = []
            elif re.fullmatch(r"[0-9a-fA-F]{8}(?:,[0-9a-fA-F]{8}){0,18}", raw):
                values[name] = [int(word, 16) for word in raw.split(",")]
            else:
                raise ValueError("invalid HFI word list")
            continue
        if ((kind, name) in (("shader","targetbytes"),("direct","movedbytes")) or
                (kind == "stream" and name in ("bytes", "dirty")) or
                (kind == "work" and name in ("framebytes", "blendbytes")) or
                (kind == "panel" and name == "traffic")):
            if key != name or not sep or not re.fullmatch("[0-9]{1,13}", raw) or int(raw) > 16000000*2880*1920*4:
                raise ValueError("invalid transfer size")
            values[name] = int(raw)
            continue
        if key != name or not sep or not re.fullmatch("[0-9a-fA-F]{1,10}", raw):
            raise ValueError("invalid journal field")
        use_hex = kind not in ("auditws","passws","passapp","whyws","whyapp","cache","execws","execapp","pin","outws","outapp","pathws","pathapp","masksws","masksapp","detailws","detailapp","routews","routeapp","pipews","pipeapp","airws","airapp","shader","direct","apps","beam","service","kmd","async","heat","tasks","task","lost","pipes","beat","wait","stall","pagefault","pace","timing","nested","mixer","final","backing","flip","blit","acd","adaptive","ladder","upper") and name in HEX and (kind, name) not in (("shutdown", "cp"), ("boot", "sqe"), ("stream", "busy"))
        value = int(raw, 16 if use_hex else 10)
        if value > 0xffffffff or (kind=="auditws" and name=="available" and value>1):
            raise ValueError("field overflow")
        values[name] = value
    return kind, values


def fault_detail(row, rev=6):
    """Keep an unavailable or unstable address distinct from a valid zero IOVA."""
    fsr, syn, valid = row["fsr"], row["syn"], row["valid"]
    if (valid not in (0, 1) or not (fsr & ~FSR_FORMAT) or row["attrs"] > 4095
            or row["sid"] > 65535 or (valid and (not fsr & 0x1fe or fsr & ~0xc00007fe))
            or (not valid and any(row[k] for k in ("far_hi", "far_lo", "sid", "attrs")))):
        raise ValueError("invalid MMU fault sample")
    info = dict(row, iova=None, region=None, checkpoint=STAGES[row["stage"]],
                permission=bool(fsr & 8), translation=bool(fsr & 2))
    if valid:
        address = row["far_hi"] << 32 | row["far_lo"]
        if address == 0xffffffffffffffff:
            raise ValueError("invalid FAR")
        regions = ((0x4000, 0x400000, "firmware-cache"), (0x60000000, 0x60004000, "dummy"),
                   (0x60400000, 0x60407000, "debug"), (0x60800000, 0x60804000, "log"),
                   (0x60804000, 0x60808000, "hfi")) if row["bank"] else (
                   (0x10000000, 0x10040000, "graphics"),)
        if rev >= 7 and not row["bank"]:
            regions = ((0x10000000, 0x1003c000, "graphics"), (0x1003c000, 0x1003d000, "guard"),
                       (0x1003d000, 0x10041000, "2d-target"), (0x10041000, 0x10042000, "guard"),
                       (0x10042000, 0x10046000, "2d-source"), (0x10046000, 0x10047000, "guard"))
        if rev >= 11 and not row["bank"]:
            regions = ((0x10028000, 0x1002c000, "metal-zero"),
                       (0x1002c000, 0x1002e000, "metal-ib"),
                       (0x1002e000, 0x1002f000, "metal-vertex"),
                       (0x1002f000, 0x10030000, "metal-fragment")) + regions
        if rev >= 12 and not row["bank"]:
            regions += ((0x11000000, 0x11000000+2880*1920*4, "transfer-source"),
                        (0x12800000, 0x12800000+2880*1920*4, "transfer-result"))
        if rev >= 16 and not row["bank"]:
            regions += tuple((base,base+2880*1920*4,name) for base,name in
                             ((0x14000000,"console"),(0x15800000,"slot-a"),
                              (0x17000000,"slot-b"),(0x19000000,"iosurface-source")))
        info.update(iova=f"0x{address:016x}", level=syn & 3, privileged=bool(syn & 32),
                    access="instruction" if syn & 64 else "write" if syn & 16 else "read",
                    region=next((label for lo, hi, label in regions if lo <= address < hi), "outside"))
    return info


# 27.3-0.0.3: the adaptive clock, between the tables and the core. Refused, it is left out and the start goes on.
ACD_COMMANDS = {11: 4, 7: 37}


def table_words(row, previous, rows, rev):
    """The words of the table of operating points (GpuProtocol.h, Votes::make). Since 27.3-0.0.23 it ends with one vote for CX for each
    of the GMU's own rates that the rail has a corner for, one to four; until then with one."""
    if rev < 51:
        return 17
    words = 14+3*rows
    sent = (*previous, row)[0]["request"] >> 8 & 255               # the first command is the table's
    return sent if rev >= 85 and sent in range(words, words+7, 2) else words


def reply_detail(row, previous, table=17, votes=0):
    """Check the nested HFI header independently of the driver's ACK counter.

    VOTES: how often the running desktop changed the frequency before the last command (rc22). Those exchanges are counted,
    not recorded one by one; each is four words each way, in queues of 1024, and takes one of the 4094 sequence numbers.
    """
    i = len(previous)
    reason = row["reason"]
    # rc21: the words of the first command go with the rows of its table.
    adaptive = [r["id"] for r in (*previous, row) if r.get("id") in ACD_COMMANDS]
    n = len(adaptive)
    COMMANDS = ((15, table), *globals()["COMMANDS"][1:2], *((c, ACD_COMMANDS[c]) for c in adaptive), *globals()["COMMANDS"][2:])
    if (i >= len(COMMANDS) or reason >= len(REASONS) or adaptive not in ([], [11], [11, 7]) or
            any(r["reason"] and not (r["reason"] == 7 and r.get("id") in ACD_COMMANDS and row["id"] != 7) for r in previous)):
        raise ValueError("unexpected HFI response")
    cmd, size = COMMANDS[i]
    votes = votes if i == 5+n else 0
    expected = ((i+votes) % 0xffe+1) << 20 | size << 8 | cmd
    valid_stage = (row["stage"] == 12 if cmd in ACD_COMMANDS else
                   row["stage"] == 11+i-(n if i > 1 else 0) if i < 5+n else 15 <= row["stage"] <= 20)
    if row["id"] != cmd or row["request"] != (0 if reason == 1 else expected) or not valid_stage:
        raise ValueError("HFI transaction mismatch")
    words = row["raw"]
    header = words[0] if words else 0
    length = header >> 8 & 255
    rx, end = row["rxr"], row["rxw"]
    if words and (rx > end or end >= 1024 or (rx | end) & 3 or
                  len(words) != min(19, end-rx, max(1, length))):
        raise ValueError("invalid HFI capture length")
    echo = words[1] if len(words) >= 2 and header & 255 != 100 else None
    error = (words[1] if header & 255 == 100 and len(words) >= 2 else
             words[2] if len(words) >= 3 else None)
    if not reason:
        tx = (sum((n+3) & ~3 for _, n in COMMANDS[:i+1])+4*votes) % 1024
        consumed = (sum((len(r["raw"])+3) & ~3 for r in previous)+4*votes) % 1024
        if (length < 3 or length != len(words) or header >> 16 & 15 != 1 or
                header & 255 not in (cmd, 126) or echo & 0xfff000ff != expected & 0xfff000ff or
                error != 0 or rx != consumed or row["txw"] != tx or (row["txr"] > tx and not votes)):
            raise ValueError("unverified HFI acknowledgement")
    return dict(row, status=REASONS[reason], declared=length, complete=bool(words) and length == len(words),
                ack_id=header & 255 if words else None, echo=echo, error=error, payload=words[3:])


def verify_engine(cp, result):
    """Require evidence both before normal-mode work and after device completion."""
    if len(cp) != 7 or [x["phase"] for x in cp] != [1, 3, 13, 14, 7, 11, 12]:
        raise ValueError("incomplete command processor history")
    if (result["boot"]["evidence"] != BOOT_TAGS[result["boot"]["rev"]] | 4 or result["power"]["scm"] != 3 or
            result["power"]["slices"] != 7 or result["power"]["gx"] & 3 or
            [result["iommu"][k] for k in ("id0", "id1", "id2")] != [0x7c017e19, 0x40000019, 0x5522]):
        raise ValueError("unexpected GPU platform")
    initial = cp[0]["mode"]
    transition = cp[2]["mode"]
    if initial > 1 or initial != result["render"]["secure"] or transition > initial:
        raise ValueError("unexpected GPU entry state")
    for i, sample in enumerate(cp):
        target = (0, 0, 10, 10, 10, 277, result["render"]["tail"])[i]
        if (sample["el"] != 2 or sample["region"] or sample["control"] or
                sample["fault"] or sample["irq"] & ~1 or sample["busy"] == 0xffffffff or
                sample["mode"] != (initial, initial, transition, 0, 0, 0, 0)[i] or
                sample["switch"] != (transition if i >= 3 else 0) or
                sample["rptr"] != target or sample["wptr"] != target or
                (i and sample["rb_ctl"] & 0x3f3f != 0x20c) or
                (i < 2 and sample["sqe_ctl"] not in (0, 2, 3)) or
                (i >= 2 and sample["sqe_ctl"] != 1) or (i == 2 and sample["busy"] & ~1)):
            raise ValueError("unverified command processor state")


def verify_pixels(draw, r, rev, phase):
    tail = draw["tail"] if rev >= 7 else 277
    if (phase != "verified" or draw["checked"] != 256 or draw["init"] != 10 or
            draw["tail"] != tail or draw["sqe_state"] & 3 != 1 or draw["busy"] & ~1 or
            draw["first"] != 0xff178ad3 or draw["last_pixel"] != 0xff178ad3 or
            (rev == 4 and draw["secure"]) or r["bad"] or r["seen"] != r["cookie"] or not r["cookie"] or
            r["rptr"] != tail or r["wptr"] != tail or
            any(draw[k] for k in ("pre_rptr", "pre_wptr", "mask", "guard", "fence_guard")) or
            any(draw[k] != r[k] for k in ("rptr", "wptr", "seen", "bad"))):
        raise ValueError("unverified pixel or fence guard")


def powered_release(sample):
    return (not sample["gxreq"] and not sample["gxinit"] and
            sample["gxack"] != 0xffffffff and sample["gxack"] & 1 and
            not sample["gxclear"] & 1 and sample["latch"] == 3 and
            all(sample[k] != 0xffffffff for k in ("client", "arbiter", "clear")))


def verify_idle_bus(sample, history, index):
    # Fenced normal paths do not touch the GX halt register. A preexisting
    # level of 3 is explicitly *not* an acknowledgement of a CX write.
    if (sample["order"] not in (1, 3) or sample["path"] == 2 or
            any(sample[k] for k in ("gxreq", "gxinit", "gxack", "gxclear", "beforedrop",
                                    "req", "prereq", "postreq")) or
            any(sample[k] == 0xffffffff for k in ("initialack", "afterack", "prepower", "preack", "postack")) or
            sample["postack"] not in (0,3) or sample["redrive"] != sample["prime"] or
            (index == 2 and sample["prepower"] != sample["gx_off"]) or
            (index >= 3 and sample["postack"] != history[2]["postack"])):
        raise ValueError("invalid idle CX ownership or power transition")
    if sample["order"] == 3:
        if (sample["path"] != 3 or sample["idle"] or sample["prepower"] & 3 or
                any(sample[k] != 3 for k in ("initialack","afterack","preack")) or
                any(sample[k] for k in ("prime","latch","client","arbiter","heldus")) or
                sample["clear"] != 3):
            raise ValueError("unverified GMU-only slumber")
    elif (sample["prime"] != int(bool(sample["preack"] & 3)) or sample["latch"] != 3 or
          not sample["client"] & 1 or not sample["arbiter"] & 2 or sample["clear"] & 3):
        raise ValueError("unverified idle CX cycle")


def verify_drain(history, cp, path=1):
    """Require ordered evidence through the point where the wired pool can be reused."""
    if len(history) != 5 or cp[-1]["busy"] & ~1:
        raise ValueError("incomplete GPU shutdown")
    for i, sample in enumerate(history, 1):
        if (sample["path"] != path or sample["why"] or sample["sqe0"] != 1 or sample["sqe1"] != 1 or
                sample["mismatch"] or sample["undo"] or sample["reset"] != int(i >= 4) or
                sample["stable"] != (2 if i >= 3 else 0) or
                [sample[k] for k in ("routes", "sync", "banks")] != ([7, 3, 3] if i == 5 else [0, 0, 0])):
            raise ValueError("unverified resource restoration")
        if i == 1:
            if any(sample[k] for k in ("idle", "client", "arbiter", "clear", "counter", "gx_off")):
                raise ValueError("premature bus halt")
            continue
        if "order" in sample:
            verify_idle_bus(sample, history, i)
        elif "gxack" in sample and not powered_release(sample):
            raise ValueError("unverified GX/CX release")
        if "order" not in sample and "beforedrop" in sample and (sample["beforedrop"]!=1 or sample["afterack"]==0xffffffff):
            raise ValueError("unconfirmed powered handshake")
        if (any(sample[k] == 0xffffffff for k in ("client", "arbiter", "counter", "gx_off", "rpmh")) or
                sample["idle"] not in (0, 3) or (sample["idle"] == 3 and not sample["gx_off"] & 1) or
                (sample.get("order") != 3 and
                 (not sample["client"] & 1 or not sample["arbiter"] & 2 or sample["clear"] & 3)) or
                any(sample[k] != history[1][k] for k in ("idle", "client", "arbiter", "clear", "counter"))):
            raise ValueError("unverified GBIF drain")
        if i >= 3 and (sample["ao_busy"] & (1 << 30) or not sample["gx_off"] & 1 or
                       any(sample[k] != history[2][k] for k in ("ao_busy", "gx_off", "rpmh"))):
            raise ValueError("unverified GX collapse")


RASTER_OPS = ("rectangles", "texture-copy", "alpha-over", "desktop-layer", "textured-rectangles",
              "recovery-copy", "snapmetal-triangle")
RASTER_ERRORS = ("none input stream submit fence idle guard pixels state journal source").split()


def completed_mismatch(row):
    return (row["done"] and row["why"] == 7 and row["limit"] == 0xfc00000 and
            0 < row["errors"] <= row["checked"] == 4096 and
            row["rb"] == row["seen"] == row["token"] != 0 and row["mark"] == 3 and
            row["end"] == row["rp"] == row["wp"] and not row["busy"] & ~1 and not row["irq"] & ~1 and
            not any(row[k] for k in ("hw", "pipe", "global", "guards", "changed")))


def raster_record(row, history, rev):
    """Check ordering and retain the last pre-submit checkpoint on a hang."""
    i = len(history) // 2
    retry = rev >= 8 and i >= 1 and completed_mismatch(history[1])
    op = 5 if retry and i == 1 else min(4, i+1-int(retry))
    index = max(0, i-2-int(retry))
    if rev >= 11 and op == 4:
        if index == 1:
            op, index = 7, 0
        else:
            index -= 1
    done = len(history) % 2
    if rev >= 9 and op == 4:
        if not done and history[-1]["op"] == 6:
            raise ValueError("work after recovery test")
        if index <= 49 and (history[-1] if done else row)["op"] == 6:
            op, index = 6, 0
    if rev >= 8:
        counts = sum(row[k] for k in ("zero", "poison", "opaque"))
        if counts > row["checked"] or (op == 4 and (counts or row["mid"] or row["endpx"])):
            raise ValueError("invalid or non-private raster diagnostics")
    if (row["stage"] != 20 or row["op"] != op or row["index"] != index or index > 48
            or row["done"] > 1 or row["why"] >= len(RASTER_ERRORS)
            or (history and history[-1]["why"] and not (op == 5 and not done))
            or (op == 4 and (row["at"] or row["want"] or row["got"]))):
        raise ValueError("invalid 2D checkpoint")
    if row["done"] != done and not (not done and row["done"] and row["why"]):
        raise ValueError("unpaired 2D checkpoint")
    if done and any(history[-1][k] != row[k] for k in ("begin", "end", "token")):
        raise ValueError("inconsistent 2D command range")
    return dict(row, operation=RASTER_OPS[op-1], failure=RASTER_ERRORS[row["why"]])


def verify_access(result, stream):
    """Do not equate a kernel allocation with an authorized client connection."""
    history = result["access_history"]
    if len(history) != len(result["stream_history"]):
        raise ValueError("missing GPU access evidence")
    previous = None
    for sample, transfer in zip(history, result["stream_history"]):
        if (sample["event"] != transfer["event"] or sample["cursor"] > transfer["frames"] or
                sample["wshello"] > transfer["ws"] or sample["hello"] > transfer["opened"] or
                sample["wshello"] > sample["hello"] or sample["live"] > sample["polls"] or
                sample["checks"] > sample["replies"] or sample["replies"] > sample["requests"]):
            raise ValueError("contradictory GPU connection evidence")
        if previous and any(previous[k] > sample[k] for k in sample if k not in ("event", "rc")):
            raise ValueError("GPU access counter regressed")
        previous = sample
    last = history[-1]
    work = result.get("work_history", [{}])[-1]
    resumed = work.get("round", 0) > 0
    before = history[0] if resumed else {"checks": 0, "replies": 0}
    native = result.get("native_history", [{}])[-1]
    jobs = native.get("draws", 0)+native.get("clears", 0)+stream["probe"]+stream["uploads"]+work.get("copies", 0)+work.get("fills", 0)
    if (last["checks"]-before["checks"] > stream["probe"] or last["replies"]-before["replies"] > jobs or
            last["hello"] > last["polls"] or (last["requests"] and not last["hello"]) or
            (stream["probe"] and not last["wshello"]) or
            (stream["returned"] == 1 and not last["checks"])):
        raise ValueError("unverified GPU transfer acknowledgement")
    connected = bool(last["wshello"])
    ok = connected and last["checks"] > before["checks"] and stream["returned"] == 1
    result.update(plugin_connected=connected, ws_handshake_verified=connected,
                  windowserver_transfer_verified=bool(stream["frames"]),
                  cursor_compatible_frame_verified=bool(last["cursor"]),
                  system_metal_upload_verified=bool(ok),
                  hybrid_acceleration_verified=bool(ok and stream["frames"]))
    if not stream["ws"]:
        phase = "no-windowserver-client"
    elif not connected:
        phase = "no-windowserver-handshake"
    elif not last["live"]:
        phase = "no-active-poll"
    elif resumed and not stream["probe"]:
        phase = "reused-connection"
    elif not stream["probe"]:
        phase = "no-probe-completion"
    elif not last["checks"]:
        phase = "no-probe-delivery"
    else:
        phase = "verified" if ok else "no-probe-ack"
    result["metal_connection"] = phase
    result["cpu_fallback_counts"] = {k: last[k] for k in ("cold", "conflict", "invalid", "rotated", "failed")}


def validate_apps(apps, dpu, event, nested=None):
    """The display register page and the APPS domain require independent evidence."""
    if apps["event"] != event:
        raise ValueError("unpaired display domain")
    if not dpu["route"]:
        return
    if (dpu["proof"] != 31 or dpu["sids"] > 255 or
            [apps[k] for k in ("cr","id0","id1","id2")] != [0x250406,0x7c017eba,0x6000006f,0x5222]):
        raise ValueError("unverified APPS domain")
    for i, sid in enumerate((0x1de0,0x1de2)):
        def reg(k):
            return apps[k+str(i)]
        kind=dpu["sids"] >> (4*i) & 15
        smr=reg("smr")
        route=reg("route")
        if kind==4:
            if nested is None or nested["event"]!=event:
                raise ValueError("missing nested translations")
            def ctx(k):
                return nested[k+str(i)]
            total = 22118400 + 131072 + 44236800 * int(dpu["room"]==2)
            if (reg("cbar") >> 16 & 3 != 3 or reg("aux") & 2 or
                    ctx("cb") != reg("cbar") >> 8 & 255 or ctx("cb") >= 111 or
                    ctx("cb") == (route & 255) or ctx("attr") & 0x300ff != reg("cbar") & 255 or
                    ctx("bytes") != total or ctx("fault") & ~0x600 or ctx("aux") & 2 or
                    ctx("why") or ctx("denied") or ctx("level")>3 or
                    (ctx("ctl") & 1 and (ctx("walk")<2 or not ctx("tcr"))) or
                    (reg("ctl") & 1 and (reg("leaves")<2 or not reg("aux")&1))):
                raise ValueError("unverified nested display bank")
        if (kind not in (1,2,3,4) or reg("error") or reg("hits") != 1 or reg("slot") >= 186 or
                not smr >> 31 or (sid ^ smr) & 0x7fff & ~(smr >> 16) or
                (route >> 16 & 3) != int(kind == 1) or
                (kind != 1 and ((route & 255) >= 111 or reg("fsr") & ~0x600 or
                                (kind!=4 and (reg("cbar") >> 16 & 3 != 1 or reg("ctl") & 1 != int(kind == 3))))) or
                (kind == 3 and (not reg("aux") & 1 or reg("leaves") < 2))):
            raise ValueError("unverified display SID or translation")


def validate_placed(row, event, us, proven, previous=None):
    panel = 2880*1920*4
    moves = row["loads"]+row["fills"]+row["stores"]
    if (row["event"] != event or row["stores"] > row["passes"] or
            row["loads"]+row["fills"] > 12*row["passes"] or row["movedbytes"] % 4 or
            not 4*moves <= row["movedbytes"] <= panel*moves or row["gpuus"] > us or
            row["checked"] > 3 or row["off"] > 1 or row["bad"] != row["off"] or
            row["rescued"] > row["stores"] or row["reasons"] > 127 or
            # A chain has one doorbell for up to sixteen jobs. A request that is
            # drawn both ways to compare them counts all of its jobs.
            not row["chains"] <= row["chained"] <= 16*row["chains"] or row["single"] > 1 or
            row["same"] > row["chains"] or (row["passes"] and not proven) or
            (previous and any(previous[k] & ~row[k] if k in ("checked","reasons") else previous[k] > row[k]
                              for k in row if k != "event"))):
        raise ValueError("inconsistent images in place")


def validate_presentation(result, index, row, d, source, win, final, w, refused=0):
    b, queue, blit = (result[k+"_history"][index] for k in ("backing", "flip", "blit"))
    if any(h["event"]!=row["event"] for h in (b,queue,blit)):
        raise ValueError("unpaired r19 samples")
    if (b["eligible"]!=final["draws"] or b["promoted"]>b["eligible"] or
            not b["six"]<=b["indices"]<=b["render"]<=b["eligible"] or
            b["eligible"]+b["nomatch"]>source["imported"] or
            b["plain"]+b["plane"]+b["tile"]>source["imported"] or
            b["eligible"]>b["plain"]+b["plane"]+b["tile"] or
            sum(b[k] for k in ("bgra","linear","tiled","other","small","pitch","unknown"))>win["stores"] or
            b["nomap"]>row["frames"]+refused+w["unchanged"]-source["imported"] or b["expired"]>win["stores"] or b["replaced"]>win["stores"]):
        raise ValueError("inconsistent r19 IOSurface layout")
    if (queue["pending"]>1 or queue["posted"]!=queue["latched"]+queue["abandoned"]+queue["pending"] or
            queue["posted"]>d["targets"] or queue["latched"]>d["flips"] or
            queue["pending"]+queue["abandoned"]+d["flips"]>d["targets"] or
            queue["postus"]>w["publishus"] or queue["waitus"]>w["wallus"]):
        raise ValueError("unverified asynchronous flip")
    if (blit["attempt"]>3 or blit["mask"]>3 or blit["status"]>5 or blit["mismatch"]>3 or
            blit["waitms"]>60000 or (not blit["attempt"] and any(blit[k] for k in blit if k!="event")) or
            (blit["attempt"] and result["panel_history"][index]["cmdack"]==1 and
             (blit["mask"]!=3 or blit["status"]!=4 or blit["mismatch"]))):
        raise ValueError("inconsistent r19 blit verification")
    for key,values in (("backing",b),("flip",queue),("blit",blit)):
        if index and any(result[key+"_history"][index-1][k]>values[k] for k in values
                         if k not in ("event","pending") and (key!="blit" or k=="attempt")):
            raise ValueError("r19 counter regressed")


def validate_mixer(m, d, event):
    if m["event"]!=event:
        raise ValueError("unpaired mixer")
    if not d["route"]:
        return
    used=m["used0"]
    ok=(m["src0"]==m["src1"]==0x4140 if m["mode"]==1 else
        m["mode"]==2 and m["src0"] in (0xc040,0x40c0) and m["src1"] in (0xc041,0x41c0))
    if (m["active"]!=3 or m["pipes"]!=0x30000 or not ok or not used or used&(used-1) or used!=m["used1"] or
            m["stage"]!=used.bit_length() or m["stage"]>11 or
            any(m["bg"+i]!=(m["src"+i] if used==1 else 0xc0c0) for i in ("0","1"))):
        raise ValueError("invalid v12 mixer ownership")


def mapped_pages(rev):
    """Fixed GPU mappings of an r12 or later desktop, without display memory."""
    return 12063 if rev>=32 else 12015 if rev>=31 else 11967 if rev>=23 else 11951 if rev>=20 else 11934 if rev>=18 else 11910


def verify_stream(result, begin, live=False):
    history = result["stream_history"]
    if not live and result["pointer"]["plane"]:
        if history or result.get("access_history") or result.get("work_history"):
            raise ValueError("mixed single-plane and cursor-plane work")
        return begin
    events = [0, 1]+[3]*(len(history)-3)+[3 if live else 2]
    if len(history) < 3 or [r["event"] for r in history] != events:
        raise ValueError("missing transfer checkpoints")
    panel = 2880*1920*4
    tail, wraps, previous = begin, 0, None
    work = result.get("work_history")
    panels = result.get("panel_history")
    dpu, native = result.get("dpu_history"), result.get("native_history")
    if dpu is not None and (len(dpu) != len(history) or len(native) != len(history)):
        raise ValueError("missing r15 checkpoint")
    if work is not None and (len(work) != len(history) or len(panels) != len(history)):
        raise ValueError("missing work samples")
    for index, row in enumerate(history):
        n, frames, uploads = (row[k] for k in ("count", "frames", "uploads"))
        probe, ready = row["probe"], int(row["event"] != 0)
        copies = fills = blends = blendbytes = published = erases = traffic = 0
        scan = draws = clears = extra = 0
        # rc22: frames the GPU copied behind their rendering, while the display's thread went on. A read through the
        # caches that showed other bytes is a job without a frame, once, and that way is given up.
        queued = result["async_history"][index]["queued"] if result.get("async_history") else 0
        refused = result["cache_history"][index]["refused"] if result.get("async_history") else 0
        if refused and (refused > 1 or not result["async_history"][index]["snoopoff"]):
            raise ValueError("unverified read coherence")
        framebytes = panel*frames
        if work:
            w = work[index]
            blends, blendbytes = w["blends"], w["blendbytes"]
            copies, fills = w["copies"], w["fills"]
            framebytes = w["framebytes"]
            band = 2880*16*4
            partial = w["partial"]
            if dpu:
                d, a = dpu[index], native[index]
                scan, draws, clears = d["targets"], a["draws"], a["clears"]
                extra = scan_pages(result, d["route"])
                if "source_history" in result:
                    source, hand, win = (result[k+"_history"][index] for k in ("source","handoff","window"))
                    if (any(v["event"] != row["event"] for v in (source,hand,win)) or
                            not result["wake_history"] or w["round"] != result["wake_history"][0]["round"] or
                            source["imported"] != source["unmapped"] or source["imported"] > frames+refused or
                            source["check"] != int(bool(source["imported"])) or
                            source["direct"] > min(d["flips"],max(0,source["imported"]-1)) or
                            (source["direct"] and not source["check"]) or hand["enabled"] > d["route"] or
                            (d["route"] and (hand["snapshot"] != 1 or hand["low"] != 1 or hand["cover"] or
                             hand["clockmask"] != 7 or hand["counter"] not in ((4,5,6,7) if "beam_history" in result else (5,7)) or hand["checks"])) or
                            win["zerocopy"] > min(source["direct"],win["matched"]) or
                            win["matched"] > min(frames,win["stores"]) or win["wsclear"] > clears or
                            win["wsdraw"]+a["drawtest"] > draws or
                            ((win["wsclear"] or win["wsdraw"] or win["stores"]) and not row["ws"]) or
                            (index and any(result[k+"_history"][index-1][field] > current[field]
                               for k,current in (("source",source),("window",win))
                               for field in current if field not in ("event","reject")))):
                        raise ValueError("inconsistent r16 presentation")
                    if "beam_history" in result:
                        nested=None
                        if "nested_history" in result:
                            nested=result["nested_history"][index]
                            validate_mixer(result["mixer_history"][index],d,row["event"])
                            final=result["final_history"][index]
                            if "flip_history" in result:
                                validate_presentation(result,index,row,d,source,win,final,w,refused)
                            if (nested["event"]!=row["event"] or final["event"]!=row["event"] or
                                    final["asked"]>win["stores"] or
                                    final["draws"]>min(final["asked"],source["imported"],win["matched"]) or
                                    final["checked"]!=int(bool(final["draws"])) or
                                    final["flips"]>min(win["zerocopy"],max(0,final["draws"]-1)) or
                                    final["drawus"]>w["frameus"] or
                                    (not final["checked"] and (final["checkus"] or final["drawus"])) or
                                    (index and any(final[k]<result["final_history"][index-1][k]
                                                   for k in final if k!="event"))):
                                raise ValueError("unverified indexed desktop pass")
                        validate_apps(result["apps_history"][index], d, row["event"], nested)
                        beam, svc = (result[k+"_history"][index] for k in ("beam","service"))
                        if (beam["event"] != row["event"] or svc["event"] != row["event"] or
                                beam["attempt"] > 1 or (result["boot"]["rev"]<22 and svc["ticks"] > 30000) or svc["end"] > 6 or
                                (svc["end"] and row["event"] != 2) or
                                (svc["end"] == 2 and (w["round"] or svc["ticks"] < 1000)) or
                                svc["checked"] != source["check"]*panel or svc["firstus"] > w["peakus"] or
                                (source["check"] and source["verifyus"] > svc["firstus"]) or
                                (not source["check"] and svc["firstus"]) or
                                (index and svc["ticks"] < result["service_history"][index-1]["ticks"]) or
                                (d["route"] and (beam["frames"] < 2 or beam["lines"] < 4 or not beam["wraps"] or
                                 not 1920 <= beam["total"] < 8192 or beam["stride"] != 11520 or
                                 beam["offset"] not in (0,5760) or beam["after"] > 3 or beam["prior"] > 3 or
                                 hand["counter"] != (beam["after"] | 4) or
                                 (beam["attempt"] and (beam["after"] != 3 or beam["prior"] == 3)) or
                                 (not beam["attempt"] and beam["after"] != beam["prior"])))):
                            raise ValueError("inconsistent r17 timing or power-cycle receipt")
                if (d["event"] != row["event"] or a["event"] != row["event"] or
                        d["route"] > 2 or d["room"] > 2 or d["flips"] > scan or scan > frames-partial or
                        (scan and d["route"] != 2) or (d["moves"] and not d["route"]) or
                        (d["route"] and (d["room"] != d["route"] or d["walk"] or
                         ("apps_history" not in result and
                          (d["proof"] != 7 or d["sids"] not in (17, 153, 157, 217, 221))) or
                         d["revision"] >> 16 != 0xc002 or d["layout"] != 0x30000)) or
                        d["latchus"] > w["publishus"] or a["drawtest"] > draws or a["drawack"] > 2 or
                        (a["drawack"] == 1 and not a["drawtest"]) or
                        a["fetchus"]+a["diffus"]+a["packus"] != w["stageus"] or
                        (index and (display_changed(result, dpu, index) or
                                    any(native[index-1][k] > a[k] for k in a if k != "event")))):
                    raise ValueError("inconsistent r15 display or render receipt")
            target = panels[index]
            mapped, published, erases, traffic = (target[k] for k in ("mapped", "published", "erases", "traffic"))
            if (target["checkfill"] > fills or target["checkcopy"] > copies or
                    target["checkcopy"] > target["checkfill"] or target["cmdack"] > 2 or
                    (target["cmdack"] == 1 and not target["checkcopy"]) or
                    (target["checkfill"] and not row["ws"]) or
                    target["event"] != row["event"] or mapped != panels[0]["mapped"] or mapped > 1 or
                    result["iommu"]["pages"] != mapped_pages(result["boot"]["rev"])+extra+mapped*(panel//4096) or
                    (not mapped and (published or erases or traffic or target["panelus"])) or
                    (mapped and (not frames-scan+blends <= published <= (frames-scan)*8+blends or row["dirty"] != framebytes or
                                 not 4*(blends+erases) <= traffic-framebytes+scan*panel <= blendbytes+erases*262144)) or
                    traffic % 4 or (index and any(panels[index-1][k] > target[k] for k in target if k != "event"))):
                raise ValueError("inconsistent GPU scanout")
            if (w["event"] != row["event"] or w["round"] != work[0]["round"] or
                    partial > max(0, frames-1) or framebytes % band or
                    not (frames-partial)*panel+partial*band <= framebytes <= frames*panel-partial*band or
                    blendbytes % 16384 or not blends*16384 <= blendbytes <= blends*262144 or
                    (a["nativeus"] if native else 0)+w["frameus"]+w["blendus"]+w["blitus"]+target["panelus"] > row["us"] or
                    (w["stageus"]+w["frameus"]+w["publishus"] > w["wallus"] and not queued) or
                    w["peakus"] > w["wallus"] or (w["unchanged"] and not frames) or
                    (index and any(work[index-1][k] > w[k] for k in w if k != "event"))):
                raise ValueError("inconsistent compositor work")
        tests = 0
        if "cache_history" in result:
            cache = result["cache_history"][index]
            pin = result["pin_history"][index]
            tests = cache["tests"]
            if ("method" in cache)!=(result["boot"]["rev"]>=29):
                raise ValueError("wrong cache layout")
            if "method" in cache:
                validate_residency(cache, result["boot"]["rev"])
                if index>1 and any(cache[k]!=result["cache_history"][1][k] for k in CACHE29):
                    raise ValueError("residency test changed")
            if (not residency_rounds(cache, result["boot"]["rev"]) or tests > 6*ready or cache["proven"] not in (0, 1) or
                    cache["control"] > tests*2048 or cache["stale"] > tests*2048 or
                    cache["cached"]+cache["cleaned"] != pin["samples"] or
                    (cache["proven"] and (not tests or (cache.get("method")!=2 and cache["control"] < 2048) or
                     cache["stale"] or cache["other"])) or cache["refused"] != refused or
                    (cache["cached"] and (not cache["proven"] or cache["checked"]+refused != 1)) or
                    cache["checked"] > min(1, cache["cached"]) or
                    (index>1 and any(cache[k]!=result["cache_history"][1][k] for k in
                     ("tests","control","stale","other","proven","trialus")))):
                raise ValueError("unverified read coherence")
        transfers = uploads+copies+fills+clears
        # Selector 37 loads, fills and stores next to its draws. The moves
        # carry no fixed size, so their exact bytes are reported.
        placed = result["direct_history"][index] if "direct_history" in result else None
        moves = placed["loads"]+placed["fills"]+placed["stores"] if placed else 0
        if placed:
            validate_placed(placed, row["event"], row["us"], result["cache_history"][index]["proven"],
                            result["direct_history"][index-1] if index else None)
        if (n > (16000000 if result["boot"]["rev"]>=31 else 60000 if result["boot"]["rev"]>=22 else 8192) or n != ready+tests+frames+refused+probe+transfers+draws+blends+published+erases+moves or row["begin"] != begin or
                row["ready"] != ready or row["bad"] or row["err"] or row["ws"] > row["opened"] or
                probe > row["ws"] or row["returned"] > 2 or (row["returned"] and not row["ws"]) or
                (transfers and not row["opened"]) or (row["event"] < 2 and n != row["event"]+tests)):
            raise ValueError("inconsistent transfer counters")
        if previous and any(previous[k] > row[k] for k in
                            ("count", "frames", "uploads", "probe", "bytes", "dirty", "us", "peak", "cpu")):
            raise ValueError("transfer counter regressed")
        # rc6 and later: frames of the native route (GpuNative.h) share the ring
        # with the display's jobs. Their lengths and their order among the jobs
        # are not in the journal, so where the ring stands cannot be predicted
        # across them: it is taken from the record, within what the counts
        # allow. The record of the native route is read a moment after this
        # one, so a frame may also show one sample late.
        kmd = result.get("kmd_history") or []
        frames_of = lambda i: kmd[i]["submits"] if 0 <= i < len(kmd) else 0
        # rc22: and a copy behind them keeps more room at the end of the ring than a job of the display does.
        if frames_of(index) != frames_of(index-1) or frames_of(index-1) != frames_of(index-2) or queued:
            jobs = n-(previous["count"] if previous else 0)+frames_of(index)-frames_of(index-2)
            if (row["tail"] > 8192-90-148+90 or not wraps <= row["wraps"] <= wraps+jobs or
                    (row["wraps"] == wraps and row["tail"] < tail)):
                raise ValueError("ring position beyond the native frames")
            tail, wraps = row["tail"], row["wraps"]
        else:
            for _ in range(previous["count"] if previous else 0, n):
                if tail+90+148 > 8192:
                    tail = 0
                    wraps += 1
                tail += 90
        token = (result["render"]["seen"] if live else result["result"]["cookie"]) ^ ((0x3d000000 if result["boot"]["rev"]>=31 else 0x3d120000) | n) if n else 0
        if "shader_history" in result:
            sh=result["shader_history"][index]
            issued=sh["issued"]
            if "airws_history" in result:
                names = ("airws", "airapp")
                if "pipews_history" in result:
                    names += ("pipews", "pipeapp")
                if "routews_history" in result:
                    names += ("routews", "routeapp")
                    for who in ("ws", "app"):
                        if result["route"+who+"_history"][index]["halfok"]>sh[who+"ok"]:
                            raise ValueError("invalid FP16 shader receipt")
                if "detailws_history" in result:
                    names += ("detailws", "detailapp", "masksws", "masksapp")
                if "pathws_history" in result:
                    names += ("pathws", "pathapp")
                if "outws_history" in result:
                    names += ("outws", "outapp")
                if "execws_history" in result:
                    names += ("execws", "execapp", "pin")
                if "whyws_history" in result:
                    names += ("whyws", "whyapp", "cache")
                if "passws_history" in result:
                    names += ("passws", "passapp")
                if "auditws_history" in result:
                    names += ("auditws",)
                for kind in names:
                    details=result[kind+"_history"]
                    detail=details[index]
                    if index and kind.startswith("masks") and any(
                            details[index-1][k] & ~detail[k] for k in detail if k!="event"):
                        raise ValueError("lost diagnostic mask")
                    if (detail["event"]!=row["event"] or
                            (index and any(detail[k]<details[index-1][k] for k in detail if k!="event"))):
                        raise ValueError("invalid AIR diagnostics")
            if (sh["event"]!=row["event"] or issued>draws-a["drawtest"] or
                    sh["wsok"]>win["wsdraw"] or sh["appok"]>draws-a["drawtest"]-win["wsdraw"] or
                    sh["wsok"]+sh["appok"]>issued or max(sh["textured"],sh["over"],sh.get("program",0),sh.get("batch",0))>issued or
                    sh.get("yield",0)>sh.get("batch",0) or
                    sh["gpuus"]>a["nativeus"] or sh["targetbytes"]%11520 or
                    not issued*11520<=sh["targetbytes"]<=panel*issued or
                    (issued and not row["opened"]) or
                    (index and any(sh[k]<result["shader_history"][index-1][k] for k in sh if k!="event"))):
                raise ValueError("inconsistent AIR shader receipt")
            layer_correction=sh["targetbytes"]-issued*16384
        else:
            layer_correction=0
        remaining = row["bytes"] - layer_correction - (ready+tests)*panel - framebytes - blendbytes - (probe+draws)*16384 - traffic - (placed["movedbytes"] if placed else 0)
        if (not row["marker"] == row["seen"] == row["rb"] == token or
                not row["rp"] == row["wp"] == (tail if n else 0) or row["tail"] != tail or
                row["wraps"] != wraps or not (16384*transfers <= remaining <= 4194304*transfers) or
                remaining % 4096 or row["dirty"] % 256 or row["dirty"] > framebytes or
                (frames and row["dirty"] < panel) or row["peak"] > row["us"] or
                not 0 <= row["job"] <= (17 if placed else 14 if "shader_history" in result else 13 if dpu else 9) or
                not (1, ready, uploads, probe, frames, blends, copies, fills, published, erases, scan, scan, draws, clears, issued if "shader_history" in result else 0,
                         *((placed["loads"], placed["stores"], placed["fills"]) if placed else ()))[row["job"]] or
                (row["job"] < 2 and n != row["job"]+tests)):
            raise ValueError("unverified transfer completion or payload")
        previous = row
    if result["boot"]["rev"] >= 13:
        verify_access(result, row)
        if dpu:
            if "source_history" in result:
                result.update(direct_source_verified=bool(source["check"]),
                              zero_copy_flip_verified=bool(source["direct"]),
                              windowserver_store_verified=bool(win["matched"] and result["ws_handshake_verified"]),
                              windowserver_clear_verified=bool(win["wsclear"] and result["ws_handshake_verified"]),
                              windowserver_draw_verified=bool(win["wsdraw"] and result["ws_handshake_verified"]))
            if "final_history" in result:
                result.update(windowserver_final_pass_verified=bool(final["draws"] and final["checked"] and
                               result["windowserver_store_verified"]), indexed_presentations=final["draws"])
            if "flip_history" in result:
                queue=result["flip_history"][-1]
                result.update(asynchronous_flip_verified=bool(queue["latched"]), async_flips=queue["latched"],
                              pending_flip=bool(queue["pending"]), indexed_scanout_flips=final["flips"])
            if "shader_history" in result:
                result.update(windowserver_shader_draws=sh["wsok"], app_shader_draws=sh["appok"],
                              windowserver_shader_verified=bool(sh["wsok"] and result["ws_handshake_verified"]
                                    and ("airws_history" not in result or sh["wcommit"])),
                              app_shader_verified=bool(sh["appok"] and
                                    ("airapp_history" not in result or sh["acommit"])))
            result.update(scanout_flips=d["flips"], dpu_latch_verified=bool(d["flips"]),
                          hardware_cursor_updates=d["moves"], hardware_cursor_verified=bool(d["moves"]),
                          native_draw_probe_verified=bool(a["drawtest"] and a["drawack"] == 1 and row["ws"]),
                          application_draws=draws-a["drawtest"], application_clears=clears,
                          stage_breakdown_us=[a[k] for k in ("fetchus","diffus","packus")])
        if work:
            result.update(gpu_cursor_composition_verified=bool(blends),
                          gpu_panel_fence_verified=bool(mapped and frames and (published or (dpu and d["flips"]))),
                          gpu_cursor_panel_fence_verified=bool(mapped and blends and published),
                          metal_command_probe_verified=bool(target["cmdack"] == 1 and
                                                           result["system_metal_upload_verified"]),
                          metal_buffer_blit_verified=bool(copies > target["checkcopy"] or
                                                          fills > target["checkfill"]),
                          application_blits=copies+fills-target["checkcopy"]-target["checkfill"],
                          gpu_main_frames=frames, skipped_unchanged=w["unchanged"],
                          packed_bytes_saved=frames*panel-framebytes,
                          active_cpu_frames=row["cpu"]-history[1]["cpu"],
                          active_cpu_cursors=w["softcursor"]-work[1]["softcursor"],
                          gpu_frame_mean_us=w["frameus"]/frames if frames else None,
                          present_mean_us=w["wallus"]/(frames+w["unchanged"]) if frames else None)
        return tail
    # r12 counted clients before IOKit policy checks. Only a request
    # actually made from the open port substantiates a connection.
    result["plugin_connected"] = bool(row["probe"] or row["returned"])
    result["system_metal_upload_verified"] = bool(probe and row["returned"] == 1)
    result["windowserver_transfer_verified"] = bool(frames)
    result["hybrid_acceleration_verified"] = bool(frames and result["system_metal_upload_verified"])
    return tail


def verify_raster(result):
    rows, layer = result["raster_history"], result["layer"]
    jobs = layer["attempts"]
    r8 = result["boot"]["rev"] >= 8
    r9 = result["boot"]["rev"] >= 9
    r11 = result["boot"]["rev"] >= 11
    retry = r8 and len(rows) >= 4 and rows[2]["op"] == 5
    if r8:
        setup = result["cache8"]
        if ([setup[k] for k in ("uche", "cche", "ways", "aperture", "limit", "raster_error")] !=
                [0x80080000, 0x1000, 0x800, 0, 0xfc00000, 7 if r9 else 0] or
                setup["rejected"] & ~(255 if r9 else 7) or
                setup["prior"] in (0xffffffff, 0xdeafbead)):
            raise ValueError("unverified X2-85 cache setup")
    if (jobs > 48 or layer["ccu"] != 0xcc900db0 or len(rows) != 2*(3+jobs+int(retry)+int(r9)+int(r11)) or
            layer["presented"] > 8 or layer["skipped"] > 3 or
            layer["presented"] + layer["stale"] + int(layer["skipped"] == 3) != jobs or
            (not jobs and layer["skipped"] not in (1, 2)) or (jobs and layer["skipped"] == 1)):
        raise ValueError("inconsistent desktop layer results")
    if r9:
        p = result["pointer"]
        if (p["plane"] != int(layer["skipped"] != 1) or p["waited"] > 20000 or p["waited"] % 100 or
                p["shown"] != layer["presented"] or p["captures"] < jobs or
                p["captures"] > jobs + int(layer["skipped"] == 2) or
                (jobs and not (p["mapped"] and p["swaps"]))):
            raise ValueError("missing desktop pointer evidence")
        if rows[-1]["op"] != 6 or result["recovery"] != dict(op=6, planned=1, confirmed=1, path=3):
            raise ValueError("missing controlled recovery")
    tail = 277
    for start, end in zip(rows[::2], rows[1::2]):
        op = start["op"]
        if op == 6 and result["boot"]["rev"] >= 12:
            tail = verify_stream(result, tail)
        until = tail + ((117, 90, 90, 90, 123, 90, 47)[op-1] if r8 else (96 if op == 1 else 69))
        token = result["result"]["cookie"] ^ (0x51000000 | start["op"] << 16 | start["index"])
        for row, pointer in ((start, tail), (end, until)):
            if op == 6 and row is end:
                if (not completed_mismatch(row) or row["errors"] != 1 or row["at"] or
                        row["want"] != 0xff1b2345 or row["got"] != 0xff13c8b2 or row["sqe"] == 0xffffffff):
                    raise ValueError("unexpected recovery readback")
                continue
            if retry and op == 1 and row is end:
                if (not completed_mismatch(row) or row["at"] >= 4096 or row["want"] == row["got"] or
                        row["sqe"] == 0xffffffff):
                    raise ValueError("unsafe rectangle retry")
                continue
            if (row["begin"] != tail or row["end"] != until or row["token"] != token or
                    row["rp"] != pointer or row["wp"] != pointer or row["busy"] & ~1 or row["irq"] & ~1 or
                    row["sqe"] == 0xffffffff or any(row[k] for k in (
                        "why", "global", "pipe", "hw", "errors", "guards", "changed", "at", "want", "got"))):
                raise ValueError("unverified 2D commands")
        if (start["seen"] or start["mark"] or start["checked"] or end["seen"] != token or
                end["mark"] != 3 or end["checked"] != 4096):
            raise ValueError("missing 2D fence or pixels")
        if op == 7:
            tri = result["triangle_history"]
            if len(tri) != 2 or any(
                    t["attrs"] != 0xec3 or t["covered"] != t["done"]*1152 or
                    t["background"] != t["done"]*2944 for t in tri):
                raise ValueError("unverified SnapMetal readback")
        middle, corner = (0xffff4020, 0xff4080bf) if op == 7 else (0xff497acd, 0xff1b2345)
        if r8 and (start["limit"] != 0xfc00000 or end["limit"] != 0xfc00000 or
                     start["rb"] or end["rb"] != token or start["mid"] or start["endpx"] or
                     (op != 4 and not (retry and op == 1) and
                      (end["opaque"] != 4096 or end["mid"] != middle or end["endpx"] != corner))):
            raise ValueError("missing RB completion or incorrect 2D samples")
        tail = until
    if result["render"]["tail"] != tail:
        raise ValueError("unverified 2D ring tail")
    if r11:
        result["metal_offscreen_verified"] = True
    result["hardware_2d_verified"] = True
    result["desktop_layer_verified"] = bool(layer["presented"])
    if r9:
        result.update(controlled_recovery_verified=True, pixel_error_recovered=True)
    if r8:
        result["rectangle_path"] = "textured" if retry else "solid"


KERNEL_STACK = 16384


def stack_record(result, kind, values, rev):
    """Bytes of kernel stack never used, from the gauge of rc3 and later.

    A gate record has what was left in the worker's start() and after its
    first journal write. Each service record has the least left so far on the
    worker, and in the draw requests of all clients since boot. 0: not armed.
    """
    name = "low" if kind == "gate" else "stack"
    if (name in values) != (rev >= 33):
        raise ValueError("invalid stack record")
    if rev < 33:
        return
    if kind == "gate":
        entry, low = values["entry"], values["low"]
        if (not entry) != (not low) or (entry and not (2048 <= entry < KERNEL_STACK and 128 <= low <= entry)):
            raise ValueError("invalid stack record")
        result["kernel_stack"] = dict(size=KERNEL_STACK, entry=entry, first_write=low, worker_least=low, caller_least=0)
        return
    seen = result.get("kernel_stack")
    stack, caller = values["stack"], values["caller"]
    if (seen is None or (not stack) != (not seen["entry"]) or stack > seen["worker_least"] or (stack and stack < 128) or
            caller >= KERNEL_STACK or (caller and caller < 128) or
            (seen["caller_least"] and not 0 < caller <= seen["caller_least"])):
        raise ValueError("inconsistent stack record")
    seen.update(worker_least=stack, caller_least=caller)


NATIVE_REGS = 111        # nativeRegs of GpuNative.h
NATIVE_STAGE_REGS = (0, 20, 25, 38, 53, 55, 109, 111)   # nativeStageRegs: stages 3 to 9
NATIVE_LATE = (0, 6, 7)                                 # nativeLateStage: stages 10 and 11
NATIVE_BEFORE = "grasbv grasbr ccunc cmpnc spnc tplnc ccu".split()
NATIVE_LAYOUT = (0x78, 0x78, 0x36, 0x20006, 0x3026, 0xc6)    # layout:: of MetalBridge.h, in the order of nativeLateRegs
# As the hardware reads them back: bit 17 of RB_CMP_NC_MODE_CNTL does not read back (measured on Surface, rc10 and rc20).
NATIVE_LAYOUT_READ = (0x78, 0x78, 0x36, 0x6, 0x3026, 0xc6)
NATIVE_AFTER = ["r"+name for name in NATIVE_BEFORE]         # rc10: read back after the write
NATIVE_BORROW = "borrow borrowed syncs snooped".split()     # rc14: the client's own pages as buffers
NATIVE_ROUTE = "route desktop opens most".split()           # rc15: WindowServer as the client
NATIVE_ASKS = ["asks"]                                      # rc16: how often a client asked whether the service is up
# rc19: memory the kernel refused (count, reasons as bits, largest request in MiB) and what the client holds (buffers, own MiB, borrowed MiB)
NATIVE_HOLDS = "refused why live own lent ask".split()
REFUSED = {1: "over-the-limit-of-one-buffer", 2: "no-free-slot", 4: "no-memory", 8: "borrowed-total-full", 16: "pages-not-pinned",
           32: "not-mapped"}
def power_word(word):
    """Broker::power in words: what the display driver's notices said last."""
    return dict(system=bool(word & 1), client=bool(word & 2), system_was_on=bool(word & 4), native_route=bool(word & 8),
                hardware_stopped=bool(word & 16), lit=not word & 32)


# rc17: why the worker left after its gate without starting the GPU (GpuDriver.h leave()).
LEAVE = {1: "suspended", 2: "no-memory", 3: "no-ticket", 4: "ended-while-waiting"}


def native_writes(stages):
    return (sum(NATIVE_STAGE_REGS[i-2]-NATIVE_STAGE_REGS[i-3] for i in range(3, 10) if stages >> i & 1) +
            sum(NATIVE_LATE[i-9]-NATIVE_LATE[i-10] for i in (10, 11) if stages >> i & 1))
NATIVE_FAILS = range(21, 38)


# rc24: read by the worker after the service has ended, behind the first record of the failure.
NATIVE_PIPES = ("pipehw", "pipeirq", "ib1", "ib1left", "ib2", "ib2left", "protect")


def native_record(result, values, rev):
    """The native route of rc6: one client's buffers and command buffers.

    Counters never fall. A failure is recorded once, with where the CP stood,
    and nothing completes after it. No window means no work.
    """
    if rev < 36 or ("stages" in values) != (rev >= 37) or ("ccu" in values) != (rev >= 39) or ("rccu" in values) != (rev >= 40) or \
            ("borrow" in values) != (rev >= 44) or ("route" in values) != (rev >= 45) or ("asks" in values) != (rev >= 46) or \
            ("refused" in values) != (rev >= 49):
        raise ValueError("unexpected native record")
    v = values
    # rc19: a refusal has a reason and a size, and nothing else has; at most 2048 buffers, within a window of 3 GiB (4 since 27.3-0.0.10);
    # at most 1536 MiB lent (3072 since 27.3-0.0.11).
    if rev >= 49 and (v["why"] > 63 or bool(v["refused"]) != bool(v["why"]) or bool(v["refused"]) != bool(v["ask"]) or v["live"] > 2048 or
                      v["own"]+v["lent"] > (4096 if rev >= 72 else 3072)+2048 or v["lent"] > (3072 if rev >= 73 else 1536)):
        raise ValueError("invalid native memory")
    # rc15: the route is how WindowServer's pages are borrowed (1 or 2), and
    # is known once WindowServer was the client; a client was admitted before
    # anything was mapped; the most pages are at least those of now, within the window.
    if rev >= 45 and (v["route"] > 2 or v["desktop"] > 1 or (v["desktop"] and not v["route"]) or (v["route"] and not v["opens"]) or
                      (v["maps"] and not v["opens"]) or v["most"] < v["pages"] or v["most"] > (0xfff00 if rev >= 72 else 0xbff00 if rev >= 49 else 0x3ff00) or
                      (v["most"] and not v["maps"])):
        raise ValueError("invalid native client")
    # rc14: pages are borrowed only where the tool chose a way (1 cleaned, 2
    # through the caches, 3 neither: the control of the tool's own check).
    # The way may be put back to none afterwards, so the
    # counts stand without it; cleaning and mappings through the caches need a
    # borrowed buffer, and such a mapping is one of the mappings.
    if rev >= 44 and (v["borrow"] > 3 or ((v["syncs"] or v["snooped"]) and not v["borrowed"]) or v["snooped"] > v["maps"]):
        raise ValueError("invalid borrowed pages")
    if rev >= 37:
        # Stage 1 the tables, 2 their link, 3 to 9 the register groups. The
        # link is what "open" means; a failed stage leaves no bit.
        s = v["stages"]
        # rc8: stage 7 (privileged access of the CP) is skipped and never done.
        if rev >= 38 and s & 0x80:
            raise ValueError("skipped native stage")
        # rc9: stages 10 and 11; a register's earlier value is there only once its stage was begun.
        most = 111+(NATIVE_LATE[-1] if rev >= 39 else 0)
        if rev >= 39 and ((any(v[k] for k in NATIVE_BEFORE[:6]) and not (s & 0x400 or v["fail"])) or
                          (v["ccu"] and not (s & 0x800 or v["fail"]))):
            raise ValueError("native register values without their stage")
        # rc10: a value read back is there only once its stage was begun; frames may keep the caches (16).
        if rev >= 40 and ((any(v[k] for k in NATIVE_AFTER[:6]) and not (s & 0x400 or v["fail"])) or
                          (v["rccu"] and not (s & 0x800 or v["fail"]))):
            raise ValueError("native register values without their stage")
        if (s & ~(0xffe if rev >= 39 else 0x3fe) or v["parts"] > (31 if rev >= 40 else 15) or (s & ~2 and not s & 2) or (s & ~6 and not s & 4) or
                (v["state"] == 1) != bool(s & 4) or (v["state"] == 2 and s) or
                v["writes"] < native_writes(s) or v["writes"] > most or
                (not v["fail"] and v["writes"] != native_writes(s))):
            raise ValueError("invalid native stages")
    before = result.get("native_route")
    # The record is read while a client may be between two counters: each pair
    # below is written in an order that keeps these relations at any moment.
    if (v["state"] > 2 or v["done"] > v["submits"] or v["calls"]+1 < v["submits"] or v["calls"] > 128*(v["submits"]+1) or
            v["unmaps"] > v["maps"] or v["pages"] > (0xbff00 if rev >= 49 else 0x3ff00) or (v["pages"] and v["maps"] == v["unmaps"]) or
            v["peak"] > v["us"] or (v["done"] and not v["peak"]) or v["us"] > 4000000*max(1, v["submits"]) or
            (v["fail"] and v["fail"] not in NATIVE_FAILS) or (v["seq"] and not v["fail"]) or (rev < 53 and v["seq"] > v["submits"]) or
            v["rp"] >= 8192 or v["wp"] >= 8192):
        raise ValueError("invalid native record")
    if v["state"] != 1:
        # Not open, or refused before anything was linked. A failed opening
        # (21 to 24) has no state yet.
        if any(v[k] for k in ("maps", "unmaps", "pages", "submits", "done", "calls", "us", "peak")) or \
                (v["state"] == 2 and (v["fail"] or v["writes"])) or (v["fail"] and v["fail"] > 24):
            raise ValueError("native work without a window")
    elif (rev < 37 and (v["writes"] != NATIVE_REGS or v["fail"] in range(21, 25))) or v["miss"] > NATIVE_REGS+NATIVE_LATE[-1]:
        raise ValueError("invalid native window")
    if not v["fail"]:
        if any(v[k] for k in ("rp", "wp", "status", "irq", "global", "pipehw", "pipeirq", "ib1", "ib1left", "ib2",
                              "ib2left", "protect", "stamp", "bv", "end")):
            raise ValueError("native failure details without a failure")
        # rc22: up to eight are under way at once.
        if v["done"] != v["submits"] and v["done"]+(8 if rev >= 52 else 1) < v["submits"]:
            raise ValueError("native submissions lost")
    elif v["fail"] >= 32 and (v["done"]+8 < v["submits"] if rev >= 52 else v["done"]+1 != v["submits"]):
        raise ValueError("invalid native failure")
    if before:
        if any(v[k] < before[k] for k in ("state", "writes", "maps", "unmaps", "submits", "done", "calls", "us", "peak")) or \
                any(v[k] < before[k] for k in NATIVE_BORROW[1:] if k in v) or \
                any(v[k] < before[k] for k in ("route", "opens", "most", "asks", "refused", "ask") if k in v) or \
                before.get("why", 0) & ~v.get("why", 0) or \
                before.get("stages", 0) & ~v.get("stages", 0) or \
                (before["state"] and v["state"] != before["state"]) or \
                (before["fail"] and any(v[k] != before[k] for k in v if k not in ("event",) and not (rev >= 54 and k in NATIVE_PIPES and not before[k]))):
            raise ValueError("inconsistent native record")
    result["native_route"] = dict(v)
    # rc20: whether the hardware lays tiled textures out as the driver was told (stage 10 done and read back).
    # rc18 and rc19 ran WindowServer without it: textures written on the CPU were read by another layout.
    if rev >= 40 and v["state"] == 1:
        result["native_layout"] = "set" if v["stages"] & 0x400 and tuple(v[k] for k in NATIVE_AFTER[:6]) in (NATIVE_LAYOUT, NATIVE_LAYOUT_READ) else "reset"
    if v.get("refused"):
        result["native_refused"] = dict(count=v["refused"], largest_mib=v["ask"], reasons=[name for bit, name in REFUSED.items() if v["why"] & bit])


def heat_record(result, v, rev):
    """rc22: the first read of the GPU's temperature sensors, one line before and one after."""
    steps = result.setdefault("heat_steps", [])
    if rev < 52 or v["step"] != len(steps)+1 or v["step"] > 2 or (v["step"] == 1 and (v["version"] or v["control"] or v["now"])) or \
            v["now"] > 1500 or (steps and (v["us"]-steps[0]["us"]) % 2**32 > 2**31):
        raise ValueError("invalid temperature record")
    steps.append(dict(v))
    result["temperature_sensors"] = "not-returned" if v["step"] == 1 else "read" if v["now"] else "no-valid-reading"


def top_level(result, rev):
    """rc23: no row above 572 MHz. 27.3-0.0.3: none that the note on the disk did not name first."""
    if rev < 53:
        return 6
    return max([3, *(v["trying"] or v["proven"] for v in result.get("ladder_history", []))])


AOSS = ("sent", "no-map", "no-descriptor", "no-link", "refused", "not-taken")
LADDER_WHY = ("start", "next-row", "desktop-left", "gpu-hung", "vote-refused", "no-answer")


def ladder_record(result, v, rev):
    """27.3-0.0.3: which rows of the table may be used, as written to the disk (GpuLadder.h)."""
    history = result.setdefault("ladder_history", [])
    if (rev < 65 or v["why"] >= len(LADDER_WHY) or bool(history) == (v["why"] == 0) or chr(v["adaptive"] & 127) not in "?+-." or
            not 3 <= v["proven"] <= v["ceiling"] <= gpu_rows(rev) or (v["trying"] and not (v["trying"] == v["proven"]+1 or rev >= 85 and v["trying"] > v["proven"])) or v["trying"] > v["ceiling"] or
            (v["trying"] and v["adaptive"] != ord("+")) or (v["adaptive"] == ord("-") and v["ceiling"] != 3) or
            v["level"] > gpu_rows(rev) or (history and v["at"] < history[-1]["at"])):
        raise ValueError("unexpected record of the frequency's rows")
    history.append(dict(v))
    mhz = lambda level: GPU_POINTS[level-1][0]//1000 if level else None
    result["gpu_rows"] = dict(adaptive=chr(v["adaptive"]), proven_mhz=mhz(v["proven"]), trying_mhz=mhz(v["trying"]), highest_mhz=mhz(v["ceiling"]),
                              saved=not v["error"], steps=[dict(why=LADDER_WHY[h["why"]], proven_mhz=mhz(h["proven"]), trying_mhz=mhz(h["trying"]),
                                                                highest_mhz=mhz(h["ceiling"]), uptime_ms=h["at"]) for h in history])


def upper_record(result, v, rev):
    """27.3-0.0.4: the votes of the rows above 915 MHz, as votes_record() checks those below."""
    if rev < 66:
        raise ValueError("unexpected upper rows")
    gone = False
    for i in (7, 8, 9):
        gx, dep = v[f"g{i}"], v[f"d{i}"]
        if not gx and not dep:
            gone = True
        elif gone or gx >> 16 < GPU_POINTS[i-1][1] or not gx & 255 or dep & 0xff != 0xff or dep >> 26 != 3 or (dep >> 14 & 63) != 63:
            raise ValueError("invalid operating point vote")


def acd_record(result, v, rev):
    """27.3-0.0.3: the always-on processor told of the adaptive clock, before the GPU starts."""
    if (rev < 65 or "adaptive_clock" in result or not result.get("ladder_history") or v["use"] > 1 or v["why"] >= len(AOSS) or
            (v["use"] and v["why"]) or v["waited"] > 20000):
        raise ValueError("unexpected notice of the adaptive clock")
    result["adaptive_clock"] = dict(use=bool(v["use"]), notice=AOSS[v["why"]] if v["use"] or v["why"] else "not-sent",
                                    link_steps=v["steps"], volume_waited_ms=v["waited"], note_error=v["read"])


def other_record(result, v, rev):
    """27.3-0.0.16: asked once, behind the notice of the adaptive clock. A start that takes the other route writes lines of its own
    from here on, which turnip_report.py reads."""
    noted = "read" in v
    if (rev < 78 or noted != (rev == 78) or "other_route" in result or "adaptive_clock" not in result or v["wanted"] > 2 or
            (v["wanted"] and noted and (v["read"] or v["used"])) or (not noted and not v["wanted"])):
        raise ValueError("unexpected line about the other route")
    result["other_route"] = dict(wanted=(None, "privileged", "plain")[v["wanted"]], **(dict(note_error=v["read"], used_error=v["used"]) if noted else {}))


def adaptive_record(result, v, rev):
    clock = result.get("adaptive_clock")
    if (rev < 65 or not clock or "firmware" in clock or v["state"] not in ((2, 3) if clock["use"] else (0,)) or
            v["acks"] not in ({2: (2,), 3: (0, 1)}.get(v["state"], (0,))) or not 1 <= v["levels"] <= gpu_rows(rev)):
        raise ValueError("unexpected answer about the adaptive clock")
    clock["firmware"] = ("not-asked", None, "accepted", "refused")[v["state"]]


def async_record(result, v, rev):
    """rc22: submissions that return before the GPU has finished, frames copied behind their rendering, and the frequency."""
    if rev < 52:
        raise ValueError("unexpected asynchronous record")
    kmd, before = result.get("native_route"), result.get("native_async")
    levels = [v[f"ms{i}"] for i in range(1, gpu_rows(rev)+1) if f"ms{i}" in v]
    if ("power" in v) != (rev >= 66) or v.get("power", 0) > 2 or v.get("steps", 0) > 6:
        raise ValueError("invalid power limit")
    if kmd is None or kmd["event"] != v["event"]:
        raise ValueError("unpaired asynchronous record")
    # rc23: twelve with three of applications; no row above 572 MHz.
    if (v["flying"] > (12 if rev >= 53 else 9) or v["snoopoff"] > 1 or v["level"] > top_level(result, rev) or v["votefails"] > 1 or v["heat"] > v["mostheat"] or
            v["mostheat"] > 1500 or v["deferred"] > v["queued"] or
            (kmd["submits"] and not v["flying"]) or (v["queued"] and not kmd["route"]) or
            (v["votes"] and not v["level"]) or (any(levels) and not v["level"]) or
            (not kmd["state"] and any(v[k] for k in ("flying", "submitus", "noroom", "scanus")))):
        raise ValueError("invalid asynchronous record")
    # The sums of microseconds have 32 bits and go around after 71 minutes of work.
    if before and any(v[k] < before[k] for k in v if k not in ("event", "level", "heat", "power", "steps") and not k.endswith("us")):
        raise ValueError("asynchronous counter regressed")
    result["native_async"] = dict(v)
    if v["level"]:
        total = sum(levels)
        result["gpu_frequency"] = dict(khz=GPU_POINTS[v["level"]-1][0], votes=v["votes"], failed=bool(v["votefails"]),
                                       seconds={str(GPU_POINTS[i][0]//1000): round(ms/1000, 1) for i, ms in enumerate(levels) if ms},
                                       mean_mhz=round(sum(GPU_POINTS[i][0]*ms for i, ms in enumerate(levels))/total/1000) if total else None)
        # Tenths of a degree in the record. No reading at all is not a temperature of zero.
        result["gpu_celsius"] = dict(last=v["heat"]/10, most=v["mostheat"]/10, invalid=v["heatbad"]) if v["mostheat"] else None
    submits, frames = kmd["submits"], v["queued"]
    result["frame_timing_us"] = dict(
        submit_call=round(v["submitus"]/submits) if submits else None, client_gap=round(v["gapus"]/submits) if submits else None,
        fence_wait=round(v["waitus"]/submits) if submits else None, gpu=round(kmd["us"]/submits) if submits else None,
        swap_call=round(v["swapus"]/frames) if frames else None, scan_copy=round(v["scanus"]/frames) if frames else None)


def tasks_record(result, v, rev):
    """rc23: all applications beside WindowServer. Added up from twenty-four places while they work."""
    kmd, before = result.get("native_route"), result.get("applications")
    if rev < 53 or kmd is None or kmd["event"] != v["event"]:
        raise ValueError("unexpected applications record")
    if (v["now"] > 24 or v["peak"] > 24 or v["now"] > v["peak"] or v["peak"] > v["opens"] or v["done"] > v["submits"] or
            (v["submits"] and not v["opens"]) or (v["turns"] and not v["opens"]) or
            (kmd["fail"] and kmd["seq"] and kmd["seq"] > v["submits"]+kmd["submits"]) or
            (before and any(v[k] < before[k] for k in ("opens", "peak", "full", "early", "turns")))):
        raise ValueError("invalid applications record")
    result["applications"] = dict(v)


def task_record(result, v, rev):
    whole = result.get("applications")
    if rev < 53 or whole is None or whole["event"] != v["event"]:
        raise ValueError("unexpected application record")
    name = b"".join(v["n%d" % i].to_bytes(4, "little") for i in range(5)).split(b"\0")[0].decode("utf-8", "replace")
    if not 1 <= v["place"] <= 24 or not v["submits"] or v["peak"] > v["us"] or (v["done"] and not v["peak"]) or v["done"] > v["submits"]:
        raise ValueError("invalid application record")
    # By process: a place is used again after its application has left.
    result.setdefault("application", {})["%d/%d" % (v["place"], v["pid"])] = dict(
        name=name, submits=v["submits"], unfinished=v["submits"]-v["done"], gpu_ms=round(v["us"]/1000),
        mean_us=round(v["us"]/v["done"]) if v["done"] else None, peak_us=v["peak"], own_mib=v["own"], lent_mib=v["lent"], refused=v["refused"],
        place=v["place"])


def lost_record(result, v, rev):
    kmd = result.get("native_route")
    if rev < 53 or kmd is None or kmd["event"] != v["event"] or not kmd["fail"] or (v["who"] > 24 and v["who"] != 255) or \
            v["taken"] > v["of"] or v["of"] > 128 or v["flying"] > 12 or v["level"] > top_level(result, rev) or (v["who"] == 255 and v["of"]):
        raise ValueError("invalid record of a lost submission")
    who = "nobody's" if not v["flying"] else "WindowServer" if not v["who"] else "copy to the display" if v["who"] == 255 else \
        next((a["name"] for a in reversed(list(result.get("application", {}).values())) if a["place"] == v["who"]), "application %d" % v["who"])
    result["hang"] = dict(of=who, command_buffers=v["of"], last_taken=v["taken"], address="%#x" % (v["high"] << 32 | v["low"]), words=v["words"],
                          ran_ms=round(v["us"]/1000), mhz=GPU_POINTS[v["level"]-1][0]//1000 if v["level"] else None, in_ring=v["flying"],
                          status={k: "%#x" % v[k] for k in ("status1", "gfx", "br", "bv", "misc")})


def pipes_record(result, v, rev):
    if rev < 53 or "hang" not in result:
        raise ValueError("unexpected record of the pipes")
    result["hang"]["reading"] = {pipe+level: dict(address="%#x" % (v[pipe+level+"h"] << 32 | v[pipe+level]), left=v[pipe+level+"left"])
                                 for pipe in ("br", "bv") for level in "12"}


BEATS = ("alive", "slow-submission", "record-waits-for-a-frame", "record-waits-for-the-lease", "lost")


def beat_record(result, v, rev):
    """rc24: how long the desktop lived, and what was going on when it no longer did."""
    before = result.get("heartbeat")
    if rev < 54 or v["why"] > 4 or v["done"] > v["submits"] or v["apps"] > 24 or v["scan"] > 2 or v["next"] > 1 or v["level"] > top_level(result, rev) or \
            (v["why"] == 1 and v["ms"] < 500) or bool(v["fail"]) != (v["why"] == 4) or v["taken"] > v["of"] or v["of"] > 128 or \
            (v["who"] > 24 and v["who"] != 255) or (before and any(v[k] < before[k] for k in ("done", "submits", "flips"))) or \
            (before and v["at"] < before["at"] < 4000000) or \
            (before and before["why"] == 4):
        raise ValueError("invalid heartbeat")
    result["heartbeat"] = dict(v)
    count = result.setdefault("heartbeats", {})
    count[BEATS[v["why"]]] = count.get(BEATS[v["why"]], 0)+1
    if v["why"]:
        # The last few: what came before a freeze.
        result["incidents"] = result.get("incidents", [])[-19:]+[dict(what=BEATS[v["why"]], at_s=round(v["at"]/1000, 1), ms=v["ms"],
            submitted=v["submits"], done=v["done"], **({"code": v["fail"]} if v["fail"] else {}))]


STALLS = ("", "frame-waits-for-its-commands", "submission-waits-for-a-frame", "frame-waits-for-a-buffer", "flip", "windowserver", "gpu", "record",
          "lend-pin", "lend-wait", "buffer-map")


def wait_record(result, v, rev):
    """rc25: who waited for whom. The display's thread and a submission waited for each other up to rc24."""
    ahead, before = result.get("native_async"), result.get("waits_us")
    if rev < 55 or ahead is None or ahead["event"] != v["event"]:
        raise ValueError("unexpected waits record")
    if (v["ordermost"] > v["orderus"] or v["heldmost"] > v["heldus"] or v["queuemost"] > v["queueus"] or v["overdue"] > v["ordered"] or
            (v["orderus"] and not v["ordered"]) or (v["heldus"] and not v["held"]) or
            (before and any(v[k] < before[k] for k in v if k != "event" and not k.endswith("us")))):
        raise ValueError("invalid waits record")
    result["waits_us"] = dict(v)


def stall_record(result, v, rev):
    # 27.3-0.0.10: the steps of making a buffer, from 5 ms on and with its pages.
    step = v["kind"] >= 8
    if (rev < (72 if step else 55) or not 1 <= v["kind"] < len(STALLS) or v["us"] < (5000 if step else 20000) or v["who"] > 24 or
            (v["who"] and v["kind"] != 6) or (step and not 1 <= v["submits"] <= 65536)):
        raise ValueError("invalid stall")
    seen = result.setdefault("stalls", [])
    if seen and v["n"] <= seen[-1]["n"]:
        raise ValueError("stalls out of order")
    seen.append(dict(n=v["n"], at_us=v["at"], what=STALLS[v["kind"]], ms=round(v["us"]/1000, 1), **{"pages" if step else "submits": v["submits"]},
                     **({"place": v["who"]} if v["who"] else {})))


def pagefault_record(result, v, rev):
    """27.3-0.0.13: addresses of the clients' own at which nothing is mapped. The GPU goes on; whose picture is wrong."""
    now, before = result.get("native_route"), result.get("page_faults")
    first = tuple(v[k] for k in ("who", "high", "low", "syn"))
    if (rev < 75 or now is None or now["event"] != v["event"] or not v["count"] or v["many"] > v["count"] or
            any(v[k] > 24 and v[k] < 254 or v[k] > 255 for k in ("who", "latewho")) or
            (v["count"] == 1 and first != tuple(v["late"+k] for k in ("who", "high", "low", "syn"))) or
            (before and (v["count"] < before["seen"] or first != before["raw"]))):
        raise ValueError("invalid page fault")
    # The latest application at that place: an earlier one may have been the first to go wrong.
    names = {a["place"]: a["name"] for a in result.get("application", {}).values()}
    said = lambda who: {0: "WindowServer", 254: "nobody", 255: "the display's copy"}.get(who) or names.get(who) or "application %d" % who
    one = lambda k: dict(of=said(v[k+"who"]), address="0x%x" % (v[k+"high"] << 32 | v[k+"low"]), what="write" if v[k+"syn"] & 16 else "read")
    result["page_faults"] = dict(seen=v["count"], crowds=v["many"], first=one(""), latest=one("late"), raw=first)


def pace_record(result, v, rev):
    """rc26: the tick against the panel, and the pointer from WindowServer's move to the panel."""
    ahead, before = result.get("native_async"), result.get("pace_raw")
    if rev < 56 or ahead is None or ahead["event"] != v["event"]:
        raise ValueError("unexpected pace record")
    counts = "locked rebased motions gap2 gap6 gap12 gap20 gap50 alone joined aged slow early taken ticklate tickmost turnlate turnmost agemost".split()
    # 27.3-0.0.2: 120 Hz has half the lines (PanelClock.h), and lines noted at the other rate stay.
    fast = rev >= 64 and 1920 < v["total"] <= 2400
    lines = 8191 if rev >= 64 else v["total"]
    if ((v["period"] and not (8166666 if fast else 16333333) <= v["period"] <= (8520001 if fast else 17000001)) or v["total"] >= 8192 or
            (v["locked"] and not (v["total"] and v["start"]+1920 <= v["total"])) or
            v["slow"] > v["aged"] or v["agemost"] > v["ageus"] or
            (v["early"] and v["earlyline"] > lines) or (v["taken"] and v["takenline"] > lines) or
            sum(v[k] for k in ("gap2", "gap6", "gap12", "gap20", "gap50")) > v["motions"]+8 or
            (before and any(v[k] < before[k] for k in counts))):
        raise ValueError("invalid pace record")
    result["pace_raw"] = dict(v)
    line_us = v["period"]/v["total"]/1000 if v["total"] else 0
    result["pointer_pace"] = dict(
        panel_hz=round(1e9/v["period"], 3) if v["period"] else None, ticks_locked=v["locked"],
        moves_received=v["motions"], gaps_ms={k: v["gap"+k] for k in ("2", "6", "12", "20", "50")},
        sent_alone=v["alone"], flips_that_joined=v["joined"], age_ms=round(v["ageus"]/v["aged"]/1000, 1) if v["aged"] else None,
        age_most_ms=round(v["agemost"]/1000, 1), slow=v["slow"], measured=v["aged"],
        # Where in the frame a flush is taken: seen gone this long before the counter of lines
        # starts again (null: never before it), and this long after at the soonest.
        taken_before_ms=round((v["total"]-v["earlyline"])*line_us/1000, 2) if v["early"] else None,
        seen_after_ms=round(v["takenline"]*line_us/1000, 2) if v["taken"] else None,
        ticks_late=v["ticklate"], tick_most_us=v["tickmost"], turns_late=v["turnlate"], turn_most_us=v["turnmost"])


def timing_record(result, v, rev):
    """rc27: the timing the firmware left, as read. Lines are derived, nothing is written."""
    if rev < 57 or "panel_timing" in result or not v["hsync"] >> 16:
        raise ValueError("unexpected panel timing")
    width = v["hsync"] >> 16
    result["panel_timing"] = dict(
        raw={k: "%#x" % v[k] for k in v}, intf_width=width, lines=v["vperiod"]//width, first_line=v["vstart"]//width,
        last_line=(v["vend"]+1)//width, fetch_line=v["fetch"]//width)


def scan_pages(result, route):
    """The display's two pictures in the GPU's tables: with the route until rc28, since rc29 from the start."""
    return 10800 if route == 2 or result.get("start_order", {}).get("scan_buffers_mapped") else 0


def display_changed(result, dpu, index):
    """What the display's checks found stays. rc29: they may come after the first records, once."""
    d, before = dpu[index], dpu[index-1]
    fixed = ("route", "room", "proof", "layout", "sids", "revision", "walk", "fmt")
    if not result.get("start_order", {}).get("alone"):
        return (any(dpu[0][k] != d[k] for k in fixed) or
                any(before[k] > d[k] for k in d if k not in ("reason", "event")))
    if any(before[k] > d[k] for k in d if k not in (*fixed, "reason", "event")) or before["route"] > d["route"]:
        return True
    first = next((v for v in dpu if v["route"]), None)
    return bool(d["route"] and (any(first[k] != d[k] for k in fixed) or
                                not any(v["route"] == d["route"] for v in result.get("attach_history", []))))


def startup_record(result, v, rev):
    """rc29: the parts of the check before the service, in microseconds."""
    if rev < 59 or "startup" in result or sum(v[k] for k in ("steps", "draw", "prepare", "fill", "copy", "read")) > 600000000:
        raise ValueError("unexpected startup record")
    result["startup"] = dict(v)


def attach_record(result, v, rev):
    """rc29: the display's own scanout, tried when the display was lit and the GPU ran."""
    history = result.setdefault("attach_history", [])
    if (rev < 59 or not result.get("start_order", {}).get("alone") or v["try"] != len(history)+1 or v["try"] > 5 or
            v["route"] > 2 or v["same"] > 1 or (v["same"] and not v["route"]) or (v["route"] and v["reason"]) or
            (history and (history[-1]["route"] or v["at"] < history[-1]["at"]))):
        raise ValueError("unexpected attach record")
    history.append(dict(v))


def screen_record(result, v, rev):
    """rc32: counted by the display while the journal reads, so only what is read in order can be compared."""
    before = result.get("screen")
    if (rev < 62 or v["event"] > 3 or v["mean"] > v["peak"] or v["layers"] > 0xffff or
            v["slow"] > v["frames"]+8 or v["compressed"] > v["frames"]+8 or (v["frames"] and not v["peak"]) or
            abs(v["lit"]-v["unlit"]) > 1 or (before and any(before[k] > v[k] for k in v if k not in ("event", "mean")))):
        raise ValueError("unexpected screen record")
    result["screen"] = dict(v)


RC23 = dict(upper=upper_record, ladder=ladder_record, acd=acd_record, other=other_record, adaptive=adaptive_record, screen=screen_record, startup=startup_record, attach=attach_record, pace=pace_record, timing=timing_record, tasks=tasks_record, task=task_record, lost=lost_record, pipes=pipes_record, beat=beat_record, wait=wait_record, stall=stall_record, pagefault=pagefault_record)


def decode(data, fat=None):
    result = dict(status="incomplete", last=STAGES[0], metal=False, offscreen=False)
    if len(data) > LIMIT:
        raise ValueError("oversize journal")
    lines = data.split(b"\n")
    partial = bool(lines.pop())
    rows, expected, stage, step, rev = {}, ["boot"], 0, 0, 0
    traps = {}
    initial_pages = None
    replies, exchanges = [], []     # the start's own commands, and with them those of the adaptive clock
    cp = []
    drain = []
    raster, triangles, streams, access, work = [], [], [], [], []
    panels, displays, native = [], [], []
    extra16 = {"window": [], "source": [], "handoff": []}
    wakes = []
    left = False
    pending_triangle = False
    for line in lines:
        kind, values = parse(line.decode("ascii"))
        if kind == "heat":
            heat_record(result, values, rev)
            continue
        if kind in RC23:
            RC23[kind](result, values, rev)
            continue
        if kind in ("gate", "service"):
            stack_record(result, kind, values, rev)
        if kind == "kmd":
            native_record(result, values, rev)
        if kind == "async":
            async_record(result, values, rev)
        if kind == "votes":
            votes_record(values, rev)
        if kind == "service" and (("quiet" in values) != (rev >= 22) or
                (rev >= 22 and (values["quiet"] > values["ticks"] or
                 values["end"] not in (0,3,4,5)))):
            raise ValueError("invalid idle interval")
        if pending_triangle:
            a = raster[-1]
            if (kind != "triangle" or values["done"] != a["done"] or
                    [values[k] for k in ("abi", "compile", "build", "vs", "fs", "ib", "reloc")] !=
                    [1, 0x44070031, 0x1e80bb6e, 768, 256, 1080, 13] or
                    values["br"] != a["seen"] or values["bv"] != a["rb"] or
                    values["covered"]+values["background"] > a["opaque"]):
                raise ValueError("inconsistent SnapMetal checkpoint")
            triangles.append(values)
            pending_triangle = False
            continue
        if len(access) > len(streams) and kind != "stream":
            raise ValueError("unpaired GPU access evidence")
        if len(work) > len(access) and kind != "access":
            raise ValueError("unpaired GPU work record")
        if len(panels) > len(work) and kind != "work":
            raise ValueError("unpaired GPU scanout record")
        if len(displays) > len(native) and kind != "native":
            raise ValueError("missing native receipt")
        if len(native) > len(panels) and kind != "panel":
            raise ValueError("missing r15 scanout")
        if rev >= 16:
            for name, history in extra16.items():
                if len(history) == len(displays):
                    if kind == name:
                        if stage != 20 or drain or expected != ["step"] or len(streams) != len(displays):
                            raise ValueError("misplaced r16 sample")
                        history.append(values)
                        break
                    if kind in (*extra16, "dpu") or len(next(iter(extra16.values()))) > len(displays):
                        raise ValueError("unpaired display source")
                    break
            else:
                if kind != "dpu":
                    raise ValueError("missing DPU sample")
            if kind in extra16:
                continue
        if kind == "dpu":
            if (rev < 15 or stage != 20 or drain or expected != ["step"] or
                    len(displays) != len(streams) or values["event"] > 3):
                raise ValueError("misplaced DPU sample")
            displays.append(values)
            continue
        if kind == "native":
            if len(displays) != len(native)+1 or displays[-1]["event"] != values["event"]:
                raise ValueError("unpaired native render record")
            native.append(values)
            continue
        if kind == "panel":
            if rev >= 15 and (len(native) != len(panels)+1 or native[-1]["event"] != values["event"]):
                raise ValueError("unpaired DPU record")
            if (rev < 14 or stage != 20 or drain or expected != ["step"] or
                    len(panels) != len(work) or values["event"] > 3):
                raise ValueError("misplaced GPU scanout record")
            panels.append(values)
            continue
        if kind == "work":
            if len(panels) != len(work)+1 or panels[-1]["event"] != values["event"]:
                raise ValueError("missing GPU scanout record")
            if (rev < 14 or stage != 20 or drain or expected != ["step"] or
                    len(work) != len(access) or values["event"] > 3):
                raise ValueError("misplaced GPU work record")
            work.append(values)
            continue
        if kind == "access":
            if rev >= 14 and (len(work) != len(access)+1 or work[-1]["event"] != values["event"]):
                raise ValueError("missing GPU work record")
            if (rev < 13 or stage != 20 or drain or expected != ["step"] or not raster or
                    raster[-1]["op"] != 7 or not raster[-1]["done"] or raster[-1]["why"] or
                    len(access) != len(streams) or values["event"] > 3):
                raise ValueError("misplaced GPU access record")
            access.append(values)
            continue
        if kind == "stream":
            event = values["event"]
            if rev >= 13 and (len(access) != len(streams)+1 or access[-1]["event"] != event):
                raise ValueError("missing GPU access record")
            if (rev < 12 or stage != 20 or len(cp) != 6 or drain or expected != ["step"] or
                    not raster or raster[-1]["op"] != 7 or not raster[-1]["done"] or raster[-1]["why"] or
                    len(streams) >= 64 or (event != len(streams) if len(streams) < 2 else
                                          event not in (2, 3) or streams[-1]["event"] == 2)):
                raise ValueError("misplaced desktop transfer")
            streams.append(values)
            continue
        if kind in ("raster", "raster8"):
            if (rev not in (range(8, max(RELEASE)+1) if kind == "raster8" else (7,)) or stage != 20 or len(cp) != 6 or drain or expected != ["step"] or
                    len(replies) != 5 or cp[-1]["event"] != 6):
                raise ValueError("misplaced 2D checkpoint")
            raster.append(raster_record(values, raster, rev))
            pending_triangle = values["op"] == 7
            continue
        if kind == "drain":
            event = values["event"]
            if ("order" in values) != (rev >= 22):
                raise ValueError("wrong CX sequence revision")
            if rev >= 22 and (values["order"] > 3 or
                    (values["order"]==3 and (values["path"]!=3 or values["redrive"] or
                     values["prime"] or values["latch"] or values["beforedrop"])) or
                    (event == 1 and any(values[k] for k in BUS22)) or
                    (event <= 2 and (values["postreq"] or values["postack"])) or
                    (event > 2 and len(drain)>=2 and any(values[k]!=drain[1][k] for k in BUS22[:4])) or
                    (event > 3 and len(drain)>=3 and any(values[k]!=drain[2][k] for k in BUS22[4:])) or
                    (values["order"] and (values["order"]==2) != (values["path"]==2))):
                raise ValueError("inconsistent CX stop order")
            if (("beforedrop" in values) != (rev >= 20) or ("gxack" in values) != (rev >= 21) or
                    (rev < 21 and values["why"] >= 17)):
                raise ValueError("wrong GBIF revision")
            if rev >= 21 and ((event==1 and any(values[k] for k in BUS21)) or
                    (event>2 and len(drain)>=2 and any(values[k]!=drain[1][k] for k in BUS21)) or
                    values["prime"]>1 or values["latch"] not in (0,3) or
                    (values["beforedrop"] and not powered_release(values))):
                raise ValueError("inconsistent GX/CX handshake")
            if rev >= 20 and ((event==1 and any(values[k] for k in BUS20)) or
                    (event>2 and len(drain)>=2 and any(values[k]!=drain[1][k] for k in BUS20)) or
                    values["redrive"]>1 or values["beforedrop"]>1 or
                    (values["beforedrop"] and (values["req"] or values["initialack"]==0xffffffff or
                     values["redrive"]!=int(bool(values["initialack"] & 3)) or values["clear"]&3 or
                     not values["client"]&1 or not values["arbiter"]&2))):
                raise ValueError("inconsistent GBIF handshake")
            if (rev < 6 or not 1 <= stage <= 20 or values["stage"] != stage or
                    expected != ["step"] or not 1 <= event <= 5 or event != len(drain)+1 or
                    values["path"] > (4 if rev >= 8 else 2) or values["why"] >= len(DRAIN_ERRORS) or
                    (drain and (values["path"] != drain[0]["path"] or values["us"] < drain[-1]["us"] or
                                (drain[-1]["why"] and values["why"] != drain[-1]["why"])))):
                raise ValueError("invalid shutdown sequence")
            drain.append(dict(values, checkpoint=DRAIN_EVENTS[event-1]))
            continue
        if kind == "engine":
            event = values["event"]
            if (rev < 5 or drain or not 1 <= event <= 7 or values["stage"] != stage or
                    expected != ["step"] or len(replies) != 5 or
                    (event != 7 and (event != len(cp)+1 or stage != (17, 17, 18, 18, 19, 20)[event-1])) or
                    (event == 7 and (len(cp) < 2 or not 17 <= stage <= 20)) or
                    (cp and cp[-1]["event"] == 7)):
                raise ValueError("misplaced command processor sample")
            cp.append(dict(values, checkpoint=CP_EVENTS[event-1]))
            continue
        if kind == "reply":
            if rev >= 6 and len(drain) != (2 if values["id"] == 33 else 0):
                raise ValueError("out-of-order shutdown reply")
            if rev < 4 or values["stage"] != stage or expected != ["step"]:
                raise ValueError("misplaced HFI response")
            if rev >= 51 and not rows.get("votes", {}).get("rows"):
                raise ValueError("HFI response without a table of operating points")
            detail = reply_detail(values, exchanges, table_words(values, exchanges, rows.get("votes", {}).get("rows", 0), rev),
                                  (result.get("native_async") or {}).get("votes", 0))
            exchanges.append(detail)
            if values["id"] in ACD_COMMANDS:
                if not result.get("adaptive_clock", {}).get("use"):
                    raise ValueError("adaptive clock without its notice")
            else:
                replies.append(detail)
            continue
        if kind == "trap":
            bank = values["bank"]
            if (rev < 3 or not 8 <= stage <= 20 or values["stage"] != stage or
                    expected != ["step"] or bank not in (0, 1) or bank in traps):
                raise ValueError("unexpected MMU fault checkpoint")
            traps[bank] = fault_detail(values, rev)
            continue
        # Reset release is preceded by an extra sync inside stage 9. Failures
        # before that sync can still reach the normal cleanup record.
        # rc17: the worker may leave after its gate, or after its wait, and then says why. Nothing follows.
        if kind == "leave":
            if (rev < 47 or "leave" in rows or values["why"] not in LEAVE or not rows.get("gate", {}).get("enabled") or
                    expected not in (["step"], ["early", "step"], ["early", "order", "step"], ["order", "step"]) or
                    ("power" in values) != (rev >= 48) or values.get("power", 0) > 63 or
                    # 4 is what ended the wait for WindowServer. Until rc17 a suspended service left before that wait;
                    # since rc18 the worker waits for it too, and leaves only if it is still suspended afterwards.
                    (values["why"] == 4 and "early" not in rows) or (rev < 48 and values["why"] == 1 and "early" in rows)):
                raise ValueError("unexpected leave record")
            rows[kind] = values
            expected = []
            left = True
            continue
        if left:
            raise ValueError("a record after the worker left")
        if kind == "armed" and rev >= 2 and stage == 9 and expected == ["step"] and kind not in rows and not traps:
            expected.insert(0, "armed")
        if not expected or expected.pop(0) != kind:
            raise ValueError("unexpected journal record")
        rows[kind] = values
        if kind == "boot":
            rev = values["rev"]
            if rev >= 19:
                extra16 = {"apps": [], "nested": [], "mixer": [], "final": [],
                           "backing": [], "flip": [], "blit": [], "beam": [], "service": [], **extra16}
            elif rev >= 18:
                extra16 = {"apps": [], "nested": [], "mixer": [], "final": [],
                           "beam": [], "service": [], **extra16}
            elif rev >= 17:
                extra16 = {"apps": [], "beam": [], "service": [], **extra16}
            if rev >= 29:
                extra16 = {"execws": [], "execapp": [], "whyws": [], "whyapp": [], "cache": [],
                           "passws": [], "passapp": [], **({"auditws": []} if rev>=30 else {}), "pin": [], **extra16}
            elif rev >= 28:
                extra16 = {"execws": [], "execapp": [], "whyws": [], "whyapp": [], "cache": [], "pin": [], **extra16}
            elif rev >= 27:
                extra16 = {"execws": [], "execapp": [], "pin": [], **extra16}
            if rev >= 26:
                extra16 = {"outws": [], "outapp": [], **extra16}
            if rev >= 25:
                extra16 = {"pathws": [], "pathapp": [], **extra16}
            if rev >= 24:
                extra16 = {"detailws": [], "detailapp": [], "masksws": [], "masksapp": [], **extra16}
            if rev >= 23:
                extra16 = {"routews": [], "routeapp": [], **extra16}
            if rev >= 22:
                extra16 = {"pipews": [], "pipeapp": [], **extra16}
            if rev >= 21:
                extra16 = {"shader": [], **({"direct": []} if rev>=32 else {}), "airws": [], "airapp": [], **extra16}
            elif rev >= 20:
                extra16 = {"shader": [], **extra16}
            if rev >= 36:
                # One record of the native route follows each service record.
                extra16 = {k: v for name, history in extra16.items()
                           for k, v in ((name, history), *((("kmd", []), *((("async", []),) if rev >= 52 else ())) if name == "service" else ()))}
            if rev not in BOOT_TAGS:
                raise ValueError("unsupported revision")
            expected.append("gate" if rev >= 10 else "step")
        elif kind == "gate":
            secs, updates = values["seconds"], values["updates"]
            if (secs > 75 or updates > max(0, secs-15) or values["enabled"] > 1 or
                    (secs and values["frames"] < values["initial"])):
                raise ValueError("invalid desktop progress")
            if ("early" in values) != (rev >= 46) or values.get("early", 0) > 1:
                raise ValueError("unexpected gate record")
            if values.get("early"):
                # rc16: on the native route the service does not wait for the desktop, and counts none of its frames.
                boot = rows["boot"]
                if (not values["enabled"] or secs or updates or values["frames"] or not boot["session"] or
                        boot["display"] != 1 or boot["args"] != 1 or boot["evidence"] != BOOT_TAGS[rev] | 4):
                    raise ValueError("GPU armed early without its evidence")
                # rc17: the worker says what it waited for before the first step.
                expected.extend(("early", "order", "step") if rev >= 59 else ("early", "step") if rev >= 47 else ("step",))
            elif values["enabled"]:
                boot = rows["boot"]
                if (not values["initial"] or values["frames"] < max(12, values["initial"]+updates) or
                        updates < 2 or not boot["session"] or boot["display"] != 1 or boot["args"] != 1 or
                        boot["evidence"] != BOOT_TAGS[rev] | 4):
                    raise ValueError("GPU armed without a live display")
                expected.append("step")
            elif secs not in (0, 75) or (updates >= 2 and values["frames"] >= 12):
                raise ValueError("invalid CPU fallback")
        elif kind == "early":
            # It waits while the display is not lit and no client has asked, a minute at most. rc18: and while the
            # service is suspended; it may be told to end before either, and then leaves.
            if (values["lit"] > 1 or values["waited"] > 60000 or values["waited"] % 100 or ("power" in values) != (rev >= 48) or
                    values.get("power", 0) > 63 or ("power" in values and values["lit"] == bool(values["power"] & 32)) or
                    (rev < 48 and values["waited"] < 60000 and not values["lit"] and not values["asks"])):
                raise ValueError("invalid early start")
            result["early_start"] = dict(values)
            if "power" in values:
                result["early_start"]["display"] = power_word(values["power"])
        elif kind == "order":
            if (("began" in values) != (rev >= 60) or values.get("echo", 0) > 1 or values.get("began", 0) > values["at"] or
                    values["alone"] > 1 or values["slots"] > 1 or values["console"] > 1 or
                    (values["slots"] and (not values["alone"] or values["reason"])) or (not values["alone"] and values["reason"]) or
                    # Until rc28's order it waits for a lit display or a client; alone it waits for nothing but the end of a sleep.
                    (not values["alone"] and not rows["early"]["lit"] and not rows["early"]["asks"] and
                     rows["early"]["waited"] < 60000 and not rows["early"]["power"] & 16)):
                raise ValueError("invalid start order")
            result["start_order"] = dict(alone=bool(values["alone"]), scan_buffers_mapped=bool(values["slots"]),
                                         reason=values["reason"], console=bool(values["console"]), uptime_ms=values["at"])
            if rev >= 60:
                result["start_order"].update(service_ms=values["began"], echoed=bool(values["echo"]))
        elif kind == "wake":
            if (any(values[k] > 1 for k in ("ticket","retained","off","quiet","accepted","fresh")) or
                    (stage == 8 and (not values["accepted"] or values["fresh"])) or
                    (stage == 22 and not values["fresh"]) or
                    (wakes and any(values[k] != wakes[0][k] for k in values if k != "fresh"))):
                raise ValueError("incoherent GPU ownership")
            if values["accepted"]:
                prior=values["oldfw"] or values["oldhfi"]
                if (bool(values["round"]) != bool(values["ticket"]) or
                        (prior and not values["ticket"]) or bool(prior) != bool(values["retained"]) or
                        values["oldfw"] not in (0,256) or values["oldhfi"] > 1 or
                        (values["ticket"] and any(values[k] != 1 for k in ("held","off","quiet")))):
                    raise ValueError("unverified retained GPU")
            wakes.append(values)
        elif kind == "pages" and stage == 9:
            initial_pages = values
        elif kind == "step":
            new = values["stage"]
            if rev >= 6 and len(drain) != (5 if new >= 21 else 0):
                raise ValueError("missing shutdown evidence")
            step += 1
            if (values["step"] != step or not 1 <= new <= 22 or
                    (new <= 20 and new != stage+1) or
                    (new == 21 and not stage) or (new == 22 and stage != 20)):
                raise ValueError("invalid checkpoint sequence")
            stage = new
            if traps and stage != 21:
                raise ValueError("trial advanced after a context fault")
            if rev >= 2 and stage == 10 and "armed" not in rows:
                raise ValueError("missing GMU pre-release record")
            if stage <= 20:
                result["last"] = STAGES[stage]
            if rev >= 16 and stage in (8,21,22):
                expected.append("wake")
            if stage == 1 or stage >= 21:
                expected.append("desktop")
            if rev >= 2 and stage in (6, 7, 21, 22):
                expected.append("clocks")
            if stage in (5, 7, 9, 21, 22):
                expected.extend(("votes", "power", "iommu", "route"))
            if rev >= 2 and stage >= 8:
                expected.extend(("micro", "queue"))
                if rev >= 3 and stage in (9, 21, 22):
                    expected.append("pages")
                if rev >= 4 and stage >= 17:
                    expected.append("render")
                    if rev >= 8:
                        expected.append("cache8")
                if stage >= 21:
                    if rev >= 7:
                        expected.append("layer")
                    if rev >= 9:
                        expected.extend(("pointer", "recovery"))
                    expected.append("fault")
            expected.extend(("shutdown", "result") if stage >= 21 else ("step",))
    boot = rows.pop("boot", {})
    session = boot.pop("session", 0)
    result["boot"] = boot
    result.update(rows)
    if rev >= 7:
        result.update(raster_history=raster, hardware_2d_verified=False, desktop_layer_verified=False)
    if rev >= 8:
        result.update(pixel_error_recovered=False, setup_error_recovered=False, rectangle_path=None)
    if rev >= 16:
        result.update({k+"_history":v for k,v in extra16.items()}, wake_history=wakes,
                      gpu_wake_verified=False, direct_source_verified=False, zero_copy_flip_verified=False,
                      windowserver_store_verified=False, windowserver_clear_verified=False,
                      windowserver_draw_verified=False)
    if rev >= 15:
        result.update(dpu_history=displays, native_history=native, dpu_latch_verified=False,
                      hardware_cursor_verified=False, native_draw_probe_verified=False)
    if rev >= 14:
        result.update(panel_history=panels, gpu_panel_fence_verified=False,
                      gpu_cursor_panel_fence_verified=False, work_history=work, gpu_cursor_composition_verified=False,
                      metal_buffer_blit_verified=False, metal_command_probe_verified=False,
                      full_metal_rendering_verified=False)
    if rev >= 13:
        result.update(access_history=access, ws_handshake_verified=False,
                      cursor_compatible_frame_verified=False, metal_connection="unverified")
    if rev >= 12:
        result.update(stream_history=streams, plugin_connected=False, system_metal_upload_verified=False,
                      windowserver_transfer_verified=False, hybrid_acceleration_verified=False)
    if rev >= 11:
        result.update(triangle_history=triangles, metal_offscreen_verified=False)
    if rev >= 9:
        result["controlled_recovery_verified"] = False
    if rev >= 5:
        result["engine_history"] = cp
    if rev >= 6:
        result.update(drain_history=drain, pixel_readback_verified=False,
                      drain_error=DRAIN_ERRORS[drain[-1]["why"]] if drain else None)
    if rev >= 4:
        result["replies"] = replies
        # rc21: what the GMU was asked to run the GPU at, once it answered that vote.
        if rev >= 51 and len(replies) >= 5 and not replies[4]["reason"]:
            result["gpu_khz"] = rows["votes"]["khz"]
        phase = rows.get("render", {}).get("phase", 0)
        if phase >= (len(RENDER_PHASES) if rev >= 5 else 13):
            raise ValueError("unknown offscreen checkpoint")
        result["render_phase"] = RENDER_PHASES[phase]
    if rev >= 3:
        result["context_faults"] = {("gmu" if k else "gfx"): v for k, v in traps.items()}
    if rev >= 2:
        fail = rows.get("power", {}).get("fail", 0)
        if fail:
            result["clock_failure"] = dict(register=hex(fail-1), name=CLOCK_REGISTERS.get(fail-1, "unknown"))
        if "micro" in rows:
            micro = rows["micro"]
            sub = micro["sub"]
            if sub >= len(MICRO):
                raise ValueError("unknown GMU checkpoint")
            result["gmu"] = dict(last=MICRO[sub], firmware_ready=(micro["boot_result"] & 511) == 256,
                                 hfi_ready=bool(micro["hfi_result"] & 1), started=bool(micro["ready"]))
        if "queue" in rows:
            reason = rows["queue"]["reason"]
            if reason >= len(REASONS):
                raise ValueError("unknown HFI reason")
            result["message_error"] = REASONS[reason]
    if fat is not None:
        slots, damaged = PROBE["slots"](fat)
        matches = [r for r in slots if r["session"] == session]
        result["efi"] = dict(damaged=len(damaged), records=len(slots))
        if slots:
            result["efi"]["latest_evidence"] = hex(slots[-1]["board"] >> 32)
        if not session:
            return result
        if len(matches) != 1 or (matches[0]["board"] >> 32) != boot["evidence"]:
            result["status"] = "efi-mismatch"
            return result
        if rev >= 5 and boot["evidence"] & 64 and (matches[0]["el"] != 2 or
                                                  matches[0]["board"] & 0xffffffff != 0x100ff):
            result["status"] = "efi-mismatch"
            return result
        result["efi"]["later_boot"] = matches[0] != slots[-1]
    if left:
        result.update(status="gpu-not-started", last="leave", reason=LEAVE[rows["leave"]["why"]])
        if "power" in rows["leave"]:
            result["display_power"] = power_word(rows["leave"]["power"])
        return result
    if expected or partial or pending_triangle:
        # A power-off can leave a complete live snapshot without a drain.
        # Validate its actual token/byte history, never synthesize a stop.
        if (rev >= 14 and len(streams) >= 3 and streams[-1]["event"] == 3 and raster and
                raster[-1]["op"] == 7 and raster[-1]["done"] and not raster[-1]["why"] and
                "render" in rows and "iommu" in rows and rows["render"]["seen"] and
                len(panels) == len(streams) and (rev < 15 or len(displays) == len(streams))):
            snapshot = result.copy()
            verify_stream(snapshot, raster[-1]["end"], live=True)
            result["live_checkpoint"] = {k: v for k, v in snapshot.items()
                                         if result.get(k) != v or k not in result}
            result["live_checkpoint"]["jobs"] = streams[-1]["count"]
            if rev >= 22:
                svc = snapshot["service_history"][-1]
                result["live_checkpoint"].update(idle_power_management="pending",
                    ticks=svc["ticks"], quiet_ticks=svc["quiet"],
                    sustained_present=bool(svc["ticks"]>1000 and any(
                        earlier["ticks"]>=1000 and sample["frames"]<streams[-1]["frames"]
                        for earlier,sample in zip(snapshot["service_history"],streams))))
            if rev >= 17:
                # Proof of work after restart is useful even if power was
                # removed before a second clean shutdown could be recorded.
                started = rows.get("micro", {})
                result["live_checkpoint"]["resumed_presentation"] = bool(
                    wakes and wakes[0]["ticket"] and wakes[0]["accepted"] and
                    started.get("boot_result") == 256 and started.get("hfi_result", 0) & 1 and
                    started.get("ready") and [r["id"] for r in replies] == [15,3,14,10,30] and
                    all(r["complete"] and not r["reason"] and r["error"] == 0 for r in replies) and
                    snapshot.get("gpu_panel_fence_verified") and snapshot.get("direct_source_verified"))
        return result
    if rev >= 10 and not rows["gate"]["enabled"]:
        result.update(status="cpu-only", last="desktop-gate",
                      reason="no-progress" if rows["gate"]["seconds"] else "missing-prerequisite")
        return result
    r, m, p, d = (rows[k] for k in ("result", "iommu", "power", "desktop"))
    if rev >= 3:
        fault = rows["fault"]
        combined = 0
        for bank, name in enumerate(("gfx", "gmu")):
            fsr = fault[name+"_fsr"]
            combined |= fsr & ~FSR_FORMAT
            if bool(fsr & ~FSR_FORMAT) != (bank in traps) or (bank in traps and (
                    traps[bank]["fsr"] != fsr or traps[bank]["syn"] != fault[name+"_syn"])):
                raise ValueError("fault journal mismatch")
        if m["fsr"] != combined:
            raise ValueError("incorrect fault summary")
    if r["stop"] != step-1 or r["pass"] != int(stage == 22):
        raise ValueError("inconsistent final checkpoint")
    if rev >= 6:
        if drain[-1]["undo"] != rows["clocks"]["undo"]:
            raise ValueError("clock restore mismatch")
        if stage == 22 or (result["render_phase"] == "verified" and drain[0]["path"] in (1, 3, 4)):
            verify_engine(cp, result)
            verify_pixels(rows["render"], r, rev, result["render_phase"])
            if cp[-1]["busy"] & ~1:
                raise ValueError("CP busy after readback")
            result["pixel_readback_verified"] = True
    if stage == 21:
        if rev >= 8 and drain[0]["path"] in (3, 4):
            path = drain[0]["path"]
            if not result["pixel_readback_verified"] or rows["cache8"]["aperture"]:
                raise ValueError("unverified idle recovery")
            if path == 3 and (not raster or len(raster) % 2 or not completed_mismatch(raster[-1]) or
                              raster[-1]["end"] != r["wptr"] or rows["cache8"]["raster_error"] != 7):
                raise ValueError("missing recoverable readback failure")
            if path == 4 and (raster or r["wptr"] != 277 or rows["cache8"]["raster_error"] != 8):
                raise ValueError("unexpected work before cache configuration")
            if r["restore"] and not drain[-1]["why"]:
                verify_drain(drain, cp, path=path)
                if (len(replies) != 6 or any(q["reason"] for q in replies) or traps or
                        any((m["fsr"], m["gfsr"], r["cm3"], r["cp"], r["irq"] & ~1)) or
                        not all(v == 1 for v in rows["shutdown"].values()) or rows["fault"]["controls"] != 1):
                    raise ValueError("unverified recovery after graphics failure")
                result["pixel_error_recovered" if path == 3 else "setup_error_recovered"] = True
        result["status"] = "stopped"
        # A failed bus drain must not conceal a *closed* desktop stream.
        # Retain only pre-stop evidence. verify_raster also sets recovery
        # flags, which cannot be promoted from this partial verification.
        if (rev >= 19 and drain[0]["path"] == 3 and drain[-1]["why"] and
                streams and streams[-1]["event"] == 2 and not streams[-1]["bad"] and
                not streams[-1]["err"] and not traps and not (m["fsr"] | m["gfsr"] |
                r["bad"] | r["cm3"] | r["cp"] | (r["irq"] & ~1)) and
                r["cookie"] == r["seen"] != 0 and r["rptr"] == r["wptr"] == rows["render"]["tail"] and
                result.get("recovery") == dict(op=6, planned=1, confirmed=1, path=3)):
            snapshot = result.copy()
            verify_raster(snapshot)
            keys = ("application_draws", "windowserver_final_pass_verified", "indexed_presentations",
                    "windowserver_draw_verified", "hardware_cursor_updates", "async_flips",
                    "windowserver_shader_draws", "app_shader_draws", "windowserver_shader_verified",
                    "app_shader_verified", "gpu_main_frames", "active_cpu_frames", "active_cpu_cursors")
            result["pre_shutdown"] = {k: snapshot[k] for k in keys if k in snapshot}
        return result
    slices = p["slices"]
    n = bin(slices).count("1")
    pages = dict(R3_PAGES, shared=11032 if rev >= 32 else 10984 if rev >= 31 else 10936 if rev >= 23 else 10920 if rev >= 20 else 10903 if rev >= 18 else 10879 if rev >= 12 else 79) if rev >= 7 else R3_PAGES
    if rev >= 3 and (traps or initial_pages != pages or rows["pages"] != pages):
        raise ValueError("unverified page attributes")
    if rev >= 6:
        verify_drain(drain, cp, path=3 if rev >= 9 else 1)
    elif rev == 5:
        verify_engine(cp, result)
    if rev >= 4:
        draw = rows["render"]
        if (len(replies) != 6 or replies[-1]["stage"] != 20 or any(x["reason"] for x in replies) or
                rows["step"]["hfi"] != replies[-1]["request"] or rows["step"]["ack"] != replies[-1]["raw"][0] or
                rows["step"]["error"] or rows["queue"]["echo"] != replies[-1]["echo"]):
            raise ValueError("missing or inconsistent HFI exchanges")
        if rev < 6:
            verify_pixels(draw, r, rev, result["render_phase"])
    if rev >= 2:
        c, a, u, q, f = (rows[k] for k in ("clocks", "armed", "micro", "queue", "fault"))
        if not (c["on"] == 0xfff and not c["undo"] and c["lock"] & 0x80000001 == 0x80000001
                and c["hub"] & 0x71f == 0x505 and c["gmu_cfg"] & 0x71f == 0x201
                and a["reset"] == 1 and a["table"] == 0x60804000 and a["fw"] == p["fw"] == 0x50020026
                and u["sub"] == 10 and u["armed"] == u["ready"] == 1
                and u["boot_result"] & 511 == 256 and u["hfi_result"] & 1 and not (u["ao"] & 0x29)
                and q["count"] == 6+sum(not v["reason"] for v in exchanges if v["id"] in ACD_COMMANDS) and not q["reason"] and f["controls"] == 1
                and not ((f["gfx_fsr"] | f["gmu_fsr"]) & (~FSR_FORMAT if rev >= 3 else -1))):
            raise ValueError("unverified GMU startup")
    if not (session and boot["evidence"] & ~4 == BOOT_TAGS[rev] and
            boot["display"] == boot["args"] == d["cpu"] == 1 and d["frames"] and
            (boot["gmu"], boot["sqe"], boot["aqe"]) == (117596, 119828, 31940) and
            0 < slices <= 7 and p["chip"] == 0x44060000 + n*16 and
            p["gmem"] == n*5376*1024 and p["fw"] and not p["fail"] and
            rows["votes"]["phase"] == 5 and m["pages"] == (mapped_pages(rev)+(scan_pages(result, displays[0]["route"]) if displays else 0)+(5400*panels[0]["mapped"] if panels else 0) if rev >= 12 else 1110 if rev >= 7 else 1103) and m["bind"] == 1 and
            not (m["reject"] | m["fsr"] | m["gfsr"] | r["cm3"] | r["cp"] |
                 (r["irq"] & ~1) | r["bad"]) and r["rptr"] == r["wptr"] == (rows["render"]["tail"] if rev >= 7 else 277) and
            r["cookie"] == r["seen"] != 0 and r["restore"] == 1 and
            all(v == 1 for v in rows["shutdown"].values())):
        raise ValueError("unverified offscreen result")
    if rev >= 7:
        verify_raster(result)
    if rev >= 16:
        wake=wakes[-1]
        result["gpu_wake_verified"]=bool(wake["ticket"] and wake["accepted"] and wake["fresh"] and
                                           result["controlled_recovery_verified"] and len(replies)==6)
    status = "2d-render-verified" if rev >= 7 else "cp-fill-verified"
    result.update(status="snapmetal-offscreen-verified" if rev >= 11 else status, offscreen=True)
    if result.get("hybrid_acceleration_verified"):
        result["status"] = "hybrid-transfer-verified"
    return result


def residency_rounds(cache, rev):
    """Control jobs that a cache record may report. rc4 repeats both rounds,
    at most three times, and only when timing alone was missing."""
    tests, clean = cache["tests"], not (cache["control"] or cache["stale"] or cache["other"])
    if rev < 34:
        return tests in (0, 2)
    if tests not in (0, 2, 4, 6) or (tests > 2 and not clean):
        return False
    # Unproven with matching controls: every attempt was used.
    return not (tests and clean and not cache.get("method", cache["proven"]) and tests != 6)


def validate_residency(cache, rev=0):
    observed=0
    for i in range(2):
        cold,hot,after=(cache[k+str(i)] for k in ("cold","hot","after"))
        if max(cold,hot,after)>1000000 or (not cache["tests"] and (cold or hot or after)):
            raise ValueError("invalid cache timing")
        if 20000<=cold<=500000 and 500<=hot<=cold//3 and 500<=after<=cold//2:
            observed|=1<<i
    method=cache["method"]
    if (cache["resident"]!=observed or method not in (0,1,2) or
            bool(method)!=bool(cache["proven"]) or
            (method and (cache["tests"] not in ((2, 4, 6) if rev >= 34 else (2,)) or cache["stale"] or cache["other"])) or
            (method==1 and cache["control"]<2048) or
            (method==2 and (observed!=3 or cache["control"]))):
        raise ValueError("invalid residency evidence")


def decode_masks(masks):
    """Observed rejection reasons. Missing data is not evidence of success."""
    def bits(key, count=1):
        return [32*i+j for i in range(count) for j in range(32)
                if masks.get(key+(str(i) if count>1 else ""), 0) & (1<<j)]
    observed = ("absent", "handle", "dimensions", "subresources", "planes",
                "buffer_or_inplace", "memoryless", "format", "swizzle")
    traits = [name for i,name in enumerate(observed, 8) if i in bits("barrier")]
    signatures = [f"color_{i}" for i in range(1,8)] + [
        "unresolved_output", "depth_output", "live_disabled_input", "duplicate_color_0"]
    signature = [name for i,name in enumerate(signatures, 17) if i in bits("barrier")]
    return dict(**({"rejected_target_traits":traits} if traits else {}),
                **({"rejected_signatures":signature} if signature else {}),
                target_formats=bits("rt", 8), constant_indices=bits("fc", 4),
                vertex_slots=bits("vslot"), fragment_slots=bits("fslot"),
                barriers=[name for i,name in enumerate(("blit","compute","render","event"))
                          if i in bits("barrier")], unsupported_operations=[("call" if i==31 else "other" if i==30 else i)
                                                for i in bits("rejects")])


def latest_desktop(directory, fat):
    """Summarize leases of r14 and later from the latest EFI boot. Ignore earlier boots."""
    slots, damaged = PROBE["slots"](fat)
    rev = next((i for i in range(14, max(RELEASE)+1) if slots and slots[-1]["board"] >> 32 == BOOT_TAGS[i] | 4), None)
    if not rev or damaged:
        raise ValueError("missing or damaged desktop EFI record")
    session = slots[-1]["session"]
    if not session or sum(r["session"] == session for r in slots) != 1:
        raise ValueError("ambiguous EFI session")
    if directory.is_symlink() or not directory.is_dir():
        raise ValueError("expected a journal directory")
    found = []
    for path in directory.iterdir():
        match = re.fullmatch(r"surface-%s-%s(?:-([0-9]{4}))?\.log" % ("gpu" if rev >= 63 else "m7", re.escape(RELEASE.get(rev, "r%d" % rev))), path.name)
        if match:
            slot = int(match[1] or 0)
            if slot >= 2048 or (match[1] and not slot):
                raise ValueError("unexpected journal number")
            found.append((slot, path))
    rows = []
    verified = ("gpu_panel_fence_verified", "gpu_cursor_panel_fence_verified",
                "gpu_cursor_composition_verified", "metal_command_probe_verified",
                "controlled_recovery_verified")
    totals = {key: 0 for key in ("gpu_main_frames", "application_blits", "skipped_unchanged",
                                 "packed_bytes_saved", "active_cpu_frames", "active_cpu_cursors")}
    for slot, path in sorted(found):
        data = read_log(path)
        first, newline, _ = data.partition(b"\n")
        if not newline:
            if rows:
                raise ValueError("unidentified trailing session")
            continue
        kind, boot = parse(first.decode("ascii"))
        if kind != "boot" or boot["rev"] != rev:
            raise ValueError("wrong journal version")
        if boot["session"] != session:
            continue
        report = decode(data, fat)
        if report["status"] == "efi-mismatch" or report["efi"]["later_boot"]:
            raise ValueError("journal does not match the last EFI entry")
        checkpoint = (report["work_history"] or [{}])[-1]
        entry = dict(slot=slot, status=report["status"], last=report["last"],
                     round=checkpoint.get("round"), metal_connection=report["metal_connection"])
        entry.update({k: report[k] for k in verified})
        if "live_checkpoint" in report:
            entry["live_checkpoint"] = report["live_checkpoint"]
        if "pre_shutdown" in report:
            entry["pre_shutdown"] = report["pre_shutdown"]
        entry["drain_error"] = report.get("drain_error")
        entry["drain"] = (report.get("drain_history") or [None])[-1]
        if rev>=21:
            groups = ["airws", "airapp"]
            if rev>=22:
                groups.extend(("pipews", "pipeapp"))
            if rev>=23:
                groups.extend(("routews", "routeapp"))
            if rev>=24:
                groups.extend(("detailws", "detailapp", "masksws", "masksapp"))
            if rev>=25:
                groups.extend(("pathws", "pathapp"))
            if rev>=26:
                groups.extend(("outws", "outapp"))
            if rev>=27:
                groups.extend(("execws", "execapp", "pin"))
            if rev>=28:
                groups.extend(("whyws", "whyapp", "cache"))
            if rev>=29:
                groups.extend(("passws", "passapp"))
            if rev>=30:
                groups.append("auditws")
            for name in groups:
                entry[name] = (report.get(name+"_history") or [None])[-1]
            if rev>=24:
                for account in ("ws", "app"):
                    masks=entry.get("masks"+account) or {}
                    entry["rejections_"+account]=decode_masks(masks)
        if rev>=20:
            if report.get("shader_history"):
                entry["shader"]=report["shader_history"][-1]
            for key in ("app_shader_verified","windowserver_shader_verified","app_shader_draws","windowserver_shader_draws"):
                if key in report: entry[key]=report[key]
        if rev>=19:
            for kind in ("backing","flip","blit"):
                entry[kind]=(report[kind+"_history"] or [None])[-1]
            for k in ("asynchronous_flip_verified","indexed_scanout_flips","pending_flip","async_flips"):
                if k in report:
                    entry[k]=report[k]
        if rev>=18:
            for kind in ("nested","mixer","final"):
                entry[kind]=(report[kind+"_history"] or [None])[-1]
            entry["windowserver_final_pass_verified"]=report.get("windowserver_final_pass_verified",False)
        if rev >= 17:
            for kind in ("apps","beam","service"):
                entry[kind]=(report[kind+"_history"] or [None])[-1]
        if rev >= 16:
            for kind in ("source","window","handoff","wake"):
                entry[kind]=(report[kind+"_history"] or [None])[-1]
            for key in ("gpu_wake_verified","direct_source_verified","zero_copy_flip_verified",
                        "windowserver_store_verified","windowserver_clear_verified","windowserver_draw_verified"):
                entry[key]=report[key]
        if rev >= 15:
            for kind in ("native", "dpu"):
                entry[kind] = (report[kind+"_history"] or [None])[-1]
            for key in ("scanout_flips", "hardware_cursor_updates", "application_draws",
                        "application_clears", "native_draw_probe_verified", "stage_breakdown_us"):
                if key in report:
                    entry[key] = report[key]
        if report["controlled_recovery_verified"] and "gpu_main_frames" in report:
            for key in totals:
                totals[key] += report[key]
                entry[key] = report[key]
            entry.update(gpu_frame_mean_us=report["gpu_frame_mean_us"],
                         present_mean_us=report["present_mean_us"])
        if checkpoint:
            # These are process-reported counters, cumulative since boot.
            entry["compatibility_totals"] = {k: checkpoint[k] for k in
                                              ("legacyrender", "legacycompute", "legacyblit")}
        rows.append(entry)
    if not rows:
        raise ValueError("no journal for this boot")
    contiguous = all(row["round"] == i and row["slot"] == rows[0]["slot"]+i
                     for i, row in enumerate(rows))
    clean = contiguous and all(row["controlled_recovery_verified"] for row in rows)
    cycle = bool(17 <= rev < 22 and len(rows) >= 2 and rows[0]["round"] == 0 and
                 rows[1]["round"] == 1 and rows[1]["slot"] == rows[0]["slot"]+1 and
                 rows[0]["controlled_recovery_verified"] and rows[0]["service"] and
                 rows[0]["service"]["end"] == 2 and
                 ((rows[1]["gpu_wake_verified"] and rows[1]["gpu_panel_fence_verified"]) or
                  rows[1].get("live_checkpoint", {}).get("resumed_presentation")))
    return dict(sessions=rows, completed_totals=totals, complete=clean,
                idle_power_management="pending" if rev>=22 else "experimental",
                automatic_resume_presented=cycle,
                gpu_restart_verified=bool(clean and len(rows) > 1 and
                                          all(row["gpu_panel_fence_verified"] for row in rows) and
                                          (rev < 16 or all(row["gpu_wake_verified"] for row in rows[1:]))),
                full_metal_rendering_verified=False)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("journal", type=Path, nargs="?")
    parser.add_argument("--efi", type=Path, help="SURFLOG/M66.BIN")
    parser.add_argument("--latest-desktop", type=Path, metavar="DIR",
                        help="summarize all journals of r14 and later from the latest EFI boot")
    args = parser.parse_args()
    if args.latest_desktop and (args.journal or not args.efi):
        parser.error("--latest-desktop requires --efi and no individual journal")
    if not args.efi and not args.journal:
        parser.error("supply a Data journal or an EFI record")
    try:
        raw = PROBE["read_file"](args.efi, len(PROBE["EMPTY"])) if args.efi else None
        if args.latest_desktop:
            result = latest_desktop(args.latest_desktop, raw)
        else:
            result = decode(read_log(args.journal) if args.journal else b"", raw)
        print(json.dumps(result, indent=2))
    except (ValueError, OSError):
        parser.error("invalid or unreadable diagnostic data")

# SPDX-License-Identifier: MIT
from pathlib import Path
import runpy
import struct
import unittest
import zlib

GPU = runpy.run_path(str(Path(__file__).resolve().parents[1] / "gpu_report.py"))
probe, decode = GPU["PROBE"], GPU["decode"]


def ring(*sessions, evidence=0x2700231f, board=0x100ff, el=2):
    data = bytearray(probe["EMPTY"])
    for i, session in enumerate(sessions, 1):
        words = [0]*128
        for key, value in dict(magic=probe["MAGIC"], phase=1, sequence=i, session=session,
                               board=(evidence << 32) | board, el=el).items():
            words[probe["FIELDS"].index(key)] = value
        words[-1] = zlib.crc32(struct.pack("<127Q", *words[:-1]))
        struct.pack_into("<128Q", data, 1024*i, *words)
    return bytes(data)


def log(stop=20, passed=True, rev=1):
    evidence = {1: "2700231f", 2: "2701231f", 3: "2702231f", 4: "2703231f"}[rev]
    lines = [f"M7 boot rev={rev} session=2b evidence={evidence} display=1 args=1 gmu=117596 sqe=119828 aqe=31940"]
    for index, stage in enumerate([*range(1, stop+1), 21+int(passed)], 1):
        lines.append(f"M7 step={index} stage={stage} us=43 reg=0 value=0 idle=0 hfi=0 ack=0 error=0")
        if rev == 4 and stage == 22:
            lines[-1] = lines[-1].replace("hfi=0 ack=0", "hfi=600321 ack=10321")
        if stage == 1 or stage > 20:
            lines.append("M7 desktop frames=34 mean_us=25 peak_us=32 over16=0 cpu=1")
        if rev >= 2 and stage in (6, 7, 21, 22):
            lines.append("M7 clocks on=fff indirect=4 cb0=0 cb1=1 xo0=8000000 xo1=8000000 rs0=0 rs1=1 "
                         "hub=505 lock=80000005 gmu_cfg=201 failed_value=0 undo=0")
        if stage in (5, 7, 9, 21, 22):
            lines.extend(("M7 votes phase=5 keys=1ff gfx=1 cx=1",
                          "M7 power initial=1 pll=0 fail=0 last=1 scm=3 slices=7 chip=44060030 gmem=16515072 fw=50020026 gx=0",
                          "M7 iommu cr=0 id0=0 id1=0 id2=0 pages=1103 tables=11 bind=1 reject=0 fsr=0 gfsr=0",
                          "M7 route index=0 smr=0 s2cr=0 control=0"))
        if rev >= 2 and stage >= 8:
            lines.append("M7 micro sub=10 available=1 scm_status=0 fuses=0 armed=1 boot_result=100 "
                         "hfi_result=1 ao=0 index_log=a ready=1")
            lines.append("M7 queue count=6 reason=0 echo=600321 wait_us=20 txr=196 txw=196 rxr=20 rxw=24")
            if rev >= 3 and stage in (9, 21, 22):
                lines.append("M7 pages privileged=1031 shared=72 cache=e03 dummy=e03 debug=e03 hfi_attrs=e43 ring=e43")
            if rev == 4 and stage >= 17:
                phase = {17: 0, 18: 5, 19: 7, 20: 11, 21: 0, 22: 12}[stage]
                lines.append(f"M7 render phase={phase} init=10 tail=277 pre_rptr=0 pre_wptr=0 mask=0 "
                             "secure=0 sqe_state=1 busy=1 rptr=277 wptr=277 seen=ace checked=256 "
                             "bad=0 guard=0 fence_guard=0 first=ff178ad3 last_pixel=ff178ad3")
            if rev == 4 and stage in (11, 12, 13, 14, 15, 20):
                i = (11, 12, 13, 14, 15, 20).index(stage)
                req = (0x10110f, 0x20a003, 0x30020e, 0x40010a, 0x50041e, 0x600321)[i]
                tx = (20, 180, 184, 188, 192, 196)[i]
                lines.append(f"M7 reply stage={stage} id={req&255} request={req:x} wait_us=43 txr={tx} "
                             f"txw={tx} rxr={4*i} rxw={4*i+4} reason=0 raw=000103{req&255:02x},{req:08x},00000000")
            if stage == 9:
                lines.append("M7 armed fw=50020026 prior_ao=0 table=60804000 reset=1")
    if rev >= 2:
        lines.append("M7 fault gfx_fsr=0 gmu_fsr=0 gfx_syn=0 gmu_syn=0 controls=1")
    lines.append("M7 shutdown cp=1 slumber=1 halt=1 released=1")
    lines.append(f"M7 result stop={stop} restore=1 rptr=277 wptr=277 cookie=ace seen=ace "
                 f"bad=0 cm3=0 cp=0 irq=1 elapsed=10 pass={int(passed)}")
    return ("\n".join(lines)+"\n").encode()


def r5log(entry=1):
    """Add the r5 engine evidence to an otherwise complete r4 test run."""
    samples = ((17, 1, 0), (17, 3, 0), (18, 13, 10), (18, 14, 10),
               (19, 7, 10), (20, 11, 277), (20, 12, 277))
    out = []
    for line in log(rev=4).decode().splitlines():
        line = line.replace("rev=4", "rev=5").replace("2703231f", "2704235f")
        line = line.replace("id0=0 id1=0 id2=0", "id0=7c017e19 id1=40000019 id2=5522")
        line = line.replace("secure=0", f"secure={entry}")
        if line.startswith("M7 step="):
            stage = int(line.split("stage=")[1].split()[0])
        out.append(line)
        if line.startswith("M7 render") and stage <= 20:
            for i, (s, phase, pointer) in enumerate(samples, 1):
                if s == stage:
                    out.append(f"M7 engine stage={s} event={i} phase={phase} el=2 mode={entry if i<4 else 0} "
                               f"region=0 control=0 switch={entry if i>=4 else 0} sqe_ctl={int(i>2)} "
                               f"rb_ctl=20c rptr={pointer} wptr={pointer} irq=0 fault=0 busy=1")
    return ("\n".join(out)+"\n").encode()


def r6log(entry=1):
    def sample(i):
        client, arbiter = (1, 2) if i >= 2 else (0, 0)
        power, rpmh, stable = (3, 15, 2) if i >= 3 else (0, 0, 0)
        routes, banks = (7, 3) if i == 5 else (0, 0)
        return (f"M7 drain stage=20 event={i} path=1 why=0 us={i} sqe0=1 sqe1=1 idle=0 "
                f"client={client} arbiter={arbiter} clear=0 counter=0 gx_off={power} rpmh={rpmh:x} "
                f"ao_busy=0 stable={stable} reset={int(i>=4)} mismatch=0 routes={routes} "
                f"sync={banks} banks={banks} undo=0")

    out = []
    for line in r5log(entry).decode().splitlines():
        line = line.replace("rev=5", "rev=6").replace("2704235f", "2705235f")
        if line.startswith("M7 reply stage=20"):
            out.extend((sample(1), sample(2), line, sample(3), sample(4), sample(5)))
        else:
            out.append(line)
    return ("\n".join(out)+"\n").encode()


class Journal(unittest.TestCase):
    def test_r6_success(self):
        for entry in (0, 1):
            raw = r6log(entry)
            report = decode(raw, ring(43, evidence=0x2705235f))
            self.assertTrue(report["pixel_readback_verified"] and report["offscreen"])
            self.assertFalse(report["metal"])
            self.assertEqual(report["drain_error"], "none")
            self.assertEqual(len(report["drain_history"]), 5)
            self.assertEqual(decode(raw, ring(43, evidence=0x2704235f))["status"], "efi-mismatch")

    def test_r6_shutdown_order(self):
        raw = r6log()
        latest = [line for line in raw.splitlines(keepends=True) if line.startswith(b"M7 drain")]
        for line in latest:
            for replacement in (b"", line+line):
                with self.assertRaises(ValueError):
                    decode(raw.replace(line, replacement))
            prefix = decode(raw[:raw.index(line)+len(line)])
            self.assertEqual(prefix["status"], "incomplete")
            self.assertFalse(prefix["offscreen"])
        ack = next(line for line in raw.splitlines(keepends=True) if b"id=33 " in line)
        with self.assertRaises(ValueError):
            decode(raw.replace(ack+latest[2], latest[2]+ack))

    def test_r6_false_pass(self):
        raw = r6log()
        for old, new in ((b"path=1", b"path=2"), (b"why=0", b"why=5"), (b"sqe1=1", b"sqe1=3"),
                         (b"idle=0 client=1", b"idle=3 client=1"), (b"client=1", b"client=ffffffff"),
                         (b"arbiter=2", b"arbiter=0"), (b"clear=0", b"clear=1"), (b"gx_off=3", b"gx_off=2"),
                         (b"gx_off=3", b"gx_off=ffffffff"), (b"ao_busy=0", b"ao_busy=40000000"),
                         (b"stable=2", b"stable=1"), (b"stable=2 reset=1", b"stable=2 reset=0"),
                         (b"mismatch=0", b"mismatch=400"), (b"routes=7", b"routes=5"),
                         (b"sync=3", b"sync=2"), (b"banks=3", b"banks=2"), (b"undo=0", b"undo=9005"),
                         (b"released=1", b"released=0"), (b"controls=1", b"controls=0")):
            with self.subTest(old=old, new=new), self.assertRaises(ValueError):
                decode(raw.replace(old, new))

    def test_r6_readback_without_restore(self):
        raw = r6log().replace(b"stage=22", b"stage=21").replace(b"pass=1", b"pass=0")
        raw = raw.replace(b"restore=1", b"restore=0").replace(b"released=1", b"released=0")
        raw = raw.replace(b"why=0 us=5", b"why=13 us=5").replace(b"sync=3 banks=3", b"sync=1 banks=1")
        result = decode(raw)
        self.assertEqual(result["status"], "stopped")
        self.assertEqual(result["drain_error"], "detach")
        self.assertTrue(result["pixel_readback_verified"])
        self.assertFalse(result["offscreen"])
        with self.assertRaises(ValueError):
            decode(raw.replace(b"guard=0", b"guard=1"))

    def test_r5_cp_modes(self):
        fat = ring(43, evidence=0x2704235f)
        for entry in (0, 1):
            report = decode(r5log(entry), fat)
            self.assertEqual(report["status"], "cp-fill-verified")
            self.assertEqual([x["mode"] for x in report["engine_history"]], [entry]*3+[0]*4)
            self.assertFalse(report["metal"])
        for wrong in (ring(43, evidence=0x2703231f), ring(43, evidence=0x2704235f, el=1),
                      ring(43, evidence=0x2704235f, board=0x101ff)):
            self.assertEqual(decode(r5log(), wrong)["status"], "efi-mismatch")

    def test_r5_cp_order(self):
        raw = r5log()
        entries = [line for line in raw.splitlines(True) if line.startswith(b"M7 engine")]
        for line in entries:
            for repl in (b"", line*2):
                with self.assertRaises(ValueError):
                    decode(raw.replace(line, repl))
        for end in (0, 2, 3, 6):
            partial = decode(raw.split(entries[end])[0]+entries[end])
            self.assertEqual(partial["status"], "incomplete")
            self.assertFalse(partial["offscreen"])
            self.assertEqual(len(partial["engine_history"]), end+1)

    def test_r5_reject_false_success(self):
        raw = r5log()
        for old, new in ((b"el=2 mode=1", b"el=1 mode=1"), (b"2704235f", b"2704235b"),
                         (b"mode=1", b"mode=ffffffff"), (b"mode=0", b"mode=1"),
                         (b"phase=14", b"phase=12"), (b"event=3", b"event=2"),
                         (b"region=0", b"region=1"), (b"control=0 switch", b"control=1 switch"),
                         (b"switch=1", b"switch=0"), (b"rb_ctl=20c", b"rb_ctl=0"),
                         (b"sqe_ctl=1", b"sqe_ctl=3"), (b"rptr=10 wptr", b"rptr=0 wptr"),
                         (b"fault=0", b"fault=1"), (b"secure=1", b"secure=0"),
                         (b"id2=5522", b"id2=1022"), (b"scm=3", b"scm=1")):
            with self.subTest(field=old), self.assertRaises(ValueError):
                decode(raw.replace(old, new))

    def test_r4_acks(self):
        raw = log(rev=4)
        report = decode(raw, ring(43, evidence=0x2703231f))
        self.assertEqual(report["status"], "cp-fill-verified")
        self.assertEqual(report["render_phase"], "verified")
        self.assertEqual([r["ack_id"] for r in report["replies"]], [15, 3, 14, 10, 30, 33])
        self.assertEqual(report["replies"][0]["raw"], [0x1030f, 0x10110f, 0])
        self.assertTrue(decode(raw.replace(b"raw=0001030f", b"raw=abc1037e"))["offscreen"])
        self.assertFalse(decode(raw, ring(43, evidence=0x2702231f))["offscreen"])
        for old, new in ((b"0001030f", b"0001030e"), (b"0001030f", b"0002030f"),
                         (b"0010110f", b"0020110f"), (b"0010110f", b"0010110e"),
                         (b"0010110f,00000000", b"0010110f,00000001"), (b"rxw=4 reason", b"rxw=0 reason"),
                         (b"0001030f", b"0001130f"), (b"0001030f", b"0001030f,0"),
                         (b"phase=12", b"phase=11"), (b"checked=256", b"checked=255"),
                         (b"guard=0", b"guard=1"), (b"fence_guard=0", b"fence_guard=1"),
                         (b"last_pixel=ff178ad3", b"last_pixel=0"), (b"seen=ace checked", b"seen=0 checked")):
            with self.subTest(field=old, value=new), self.assertRaises(ValueError):
                decode(raw.replace(old, new))

    def test_r4_incomplete(self):
        raw = log(rev=4)
        line = next(x+b"\n" for x in raw.splitlines() if x.startswith(b"M7 reply"))
        for replacement in (b"", line*2):
            with self.assertRaises(ValueError):
                decode(raw.replace(line, replacement))
        cut = raw.split(line)[0]+line
        self.assertEqual(decode(cut)["status"], "incomplete")
        self.assertEqual(len(decode(cut)["replies"]), 1)
        self.assertEqual(decode(cut[:-2])["replies"], [])
        self.assertFalse(decode(raw.split(b"M7 result")[0])["offscreen"])

    def test_r4_payloads(self):
        raw = log(11, False, 4)
        prefix = b"reason=0 raw=0001030f,0010110f,00000000"
        for reason, words, complete in ((4, b"00000464,00000081,00000000,00000000", True),
                                        (7, b"0001030f,0010110f,00000003", True),
                                        (3, b"0001050f,0010110f,00000003,11111111", False),
                                        (9, b"-", False)):
            report = decode(raw.replace(prefix, b"reason=%d raw=" % reason+words))
            reply = report["replies"][0]
            self.assertEqual(reply["complete"], complete)
            self.assertFalse(report["offscreen"])
            self.assertEqual(reply["error"], {4: 129, 7: 3, 3: 3, 9: None}[reason])
        full = b"reason=0 raw=0001130f,0010110f,00000000"+b",00000000"*15+b",fedcba98"
        report = decode(raw.replace(prefix, full).replace(b"rxw=4 reason", b"rxw=20 reason"))
        self.assertEqual(report["replies"][0]["payload"], [0]*15+[0xfedcba98])
        with self.assertRaises(ValueError):
            decode(raw.replace(prefix, full+b",11111111"))

    def test_r3_mappings(self):
        raw = log(rev=3).replace(b"gfx_fsr=0 gmu_fsr=0", b"gfx_fsr=400 gmu_fsr=400")
        report = decode(raw, ring(43, evidence=0x2702231f))
        self.assertTrue(report["offscreen"])
        self.assertEqual(report["context_faults"], {})
        self.assertEqual(decode(raw, ring(43, evidence=0x2701231f))["status"], "efi-mismatch")
        for old, new in ((b"cache=e03", b"cache=e43"), (b"hfi_attrs=e43", b"hfi_attrs=e03"),
                         (b"privileged=1031", b"privileged=1020"), (b"gmu_fsr=400", b"gmu_fsr=408")):
            with self.assertRaises(ValueError):
                decode(raw.replace(old, new, 1))
        for stop in range(1, 21):
            self.assertEqual(decode(log(stop, False, 3))["status"], "stopped")

    def test_r3_firmware_fault(self):
        line = b"M7 trap stage=9 bank=1 fsr=408 syn=50063 valid=1 far_hi=0 far_lo=4320 sid=5 attrs=e43\n"
        raw = log(9, False, 3).replace(b"M7 step=10", line+b"M7 step=10")
        raw = raw.replace(b"gmu_fsr=0 gfx_syn=0 gmu_syn=0", b"gmu_fsr=408 gfx_syn=0 gmu_syn=50063")
        raw = raw.replace(b" fsr=0 gfsr", b" fsr=8 gfsr")
        fault = decode(raw)["context_faults"]["gmu"]
        self.assertEqual(fault["iova"], "0x0000000000004320")
        self.assertEqual((fault["level"], fault["access"], fault["region"]), (3, "instruction", "firmware-cache"))
        self.assertTrue(fault["permission"] and fault["privileged"])
        cut = decode(raw.split(b"M7 step=10")[0])
        self.assertEqual(cut["status"], "incomplete")
        self.assertEqual(cut["context_faults"]["gmu"], fault)
        for bad in (b"", line*2, line.replace(b"stage=9", b"stage=8"),
                    line.replace(b"valid=1", b"valid=0"), line.replace(b"syn=50063", b"syn=0")):
            with self.assertRaises(ValueError):
                decode(raw.replace(line, bad))

    def test_r3_address_width(self):
        detail = GPU["fault_detail"]
        fault = dict(fsr=0x402, bank=0, syn=0x13, valid=1, far_hi=1, far_lo=0, sid=1, stage=18, attrs=0)
        self.assertEqual(detail(fault)["iova"], "0x0000000100000000")
        self.assertEqual(detail(fault)["access"], "write")
        fault.update(far_hi=0)
        self.assertEqual(detail(fault)["iova"], "0x0000000000000000")
        fault.update(valid=0, sid=0)
        self.assertIsNone(detail(fault)["iova"])

    def test_r2(self):
        raw = log(rev=2)
        report = decode(raw, ring(43, evidence=0x2701231f))
        self.assertTrue(report["offscreen"] and report["gmu"]["started"])
        self.assertEqual(report["clocks"]["xo1"], 0x8000000)
        self.assertEqual(decode(raw, ring(43))["status"], "efi-mismatch")
        for stage in range(1, 21):
            self.assertEqual(decode(log(stage, False, 2))["status"], "stopped")
        stop = log(5, False, 2).replace(b" fail=0 ", b" fail=9009 ")
        self.assertEqual(decode(stop)["clock_failure"]["name"], "CXO_AON")
        self.assertEqual(decode(raw.split(b"M7 step=10 ")[0])["status"], "incomplete")
        self.assertEqual(decode(raw.split(b"M7 step=10 ")[0])["armed"]["reset"], 1)

    def test_r2_rejects_incomplete_proof(self):
        raw = log(rev=2)
        for old, new in ((b"boot_result=100", b"boot_result=0"), (b"count=6", b"count=5"),
                         (b"lock=80000005", b"lock=5"), (b"ao=0", b"ao=29"), (b"undo=0", b"undo=1"),
                         (b"table=60804000", b"table=0"), (b"on=fff", b"on=fe0"),
                         (b"armed=1", b"armed=0"), (b"reason=0", b"reason=7"),
                         (b"gfx_fsr=0", b"gfx_fsr=2"), (b"controls=1", b"controls=0")):
            with self.assertRaises(ValueError):
                decode(raw.replace(old, new))
        with self.assertRaises(ValueError):
            decode(b"\n".join(line for line in raw.split(b"\n") if not line.startswith(b"M7 armed ")))

    def test_complete(self):
        report = decode(log(), ring(1, 43, 51))
        self.assertTrue(report["offscreen"] and report["efi"]["later_boot"])
        self.assertFalse(report["metal"])
        self.assertEqual(decode(log(), ring(8))["status"], "efi-mismatch")
        self.assertEqual(decode(log(), ring(43, 43))["status"], "efi-mismatch")
        self.assertEqual(decode(b"", ring(8))["efi"]["latest_evidence"], "0x2700231f")

    def test_early_stop(self):
        for stage in range(1, 21):
            self.assertEqual(decode(log(stage, False))["status"], "stopped")
        for n in range(0, len(log()), 43):
            self.assertEqual(decode(log()[:n])["status"], "incomplete")
        self.assertEqual(decode(log().split(b"M7 step=11")[0])["last"], "hfi-ready")

    def test_corrupt(self):
        for old, new in ((b"seen=ace", b"seen=0"), (b"cpu=1", b"cpu=0"), (b"fsr=0", b"fsr=3"),
                         (b"restore=1", b"restore=0"), (b"slumber=1", b"slumber=0"),
                         (b"bad=0", b"bad=1"), (b"step=3 ", b"step=2 "),
                         (b"stage=3 ", b"stage=4 "), (b"pass=1", b"pass=0"),
                         (b"rptr=277", b"rptr=10"), (b"evidence=2700231f", b"evidence=27000009")):
            with self.assertRaises(ValueError):
                decode(log().replace(old, new))
        with self.assertRaises(ValueError):
            decode(log()*2)
        with self.assertRaises(ValueError):
            decode(log(), b"x"*17408)

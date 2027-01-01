# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
from pathlib import Path
import runpy
import struct
import tempfile
import unittest
import zlib

GPU = runpy.run_path(str(Path(__file__).resolve().parents[2] / "diagnostics/gpu_report.py"))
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


def r7log(layers=1, *, r8=False, r9=False, retry=False, r11=False):
    r9 = r9 or r11
    r8 = r8 or r9
    rev = 11 if r11 else 9 if r9 else 8 if r8 else 7
    raw = r6log().decode().replace("rev=6", f"rev={rev}").replace("2705235f", f"270{rev-1:x}235f")
    if r9:
        raw = raw.replace("path=1", "path=3")
    raw = raw.replace("shared=72", "shared=79").replace("pages=1103", "pages=1110")
    out = []
    tail = 277
    for line in raw.splitlines():
        if line.startswith("M7 engine stage=20 event=7"):
            jobs = [(1, 0)] + ([(5, 0)] if retry else []) + [(2, 0), (3, 0)]
            if r11:
                jobs.append((7, 0))
            for op, index in jobs + [(4, i+1) for i in range(layers)] + ([(6, 0)] if r9 else []):
                end = tail + ((117, 90, 90, 90, 123, 90, 47)[op-1] if r8 else (96 if op == 1 else 69))
                token = 0x51000ace ^ (op << 16) ^ index
                for done in (0, 1):
                    ptr = end if done else tail
                    failed = retry and op == 1 and done
                    probe = op == 6 and done
                    out.append(f"M7 raster{'8' if r8 else ''} stage=20 op={op} index={index} done={done} why={7 if failed or probe else 0} begin={tail} "
                               f"end={end} token={token:x} seen={token*done:x} mark={3*done} us={done} "
                               f"rp={ptr} wp={ptr} busy=1 irq=0 global=0 pipe=0 hw=0 sqe=ab "
                               f"checked={4096*done} errors={4096 if failed else int(probe)} guards=0 changed=0 at=0 "
                               f"want={'ff1b2345' if failed or probe else '0'} got={'ff13c8b2' if probe else '0'}")
                    if r8:
                        pattern = int(done and not failed and op != 4)
                        out[-1] += (f" rb={token*done:x} zero={4096 if failed else 0} poison=0 opaque={4096*pattern} "
                                    f"mid={0xff497acd*pattern:x} endpx={0xff1b2345*pattern:x} limit=fc00000")
                    if op == 7:
                        if done:
                            out[-1] = out[-1].replace("ff497acd", "ffff4020").replace("ff1b2345", "ff4080bf")
                        out.append(f"M7 triangle done={done} abi=1 compile=44070031 build=1e80bb6e vs=768 fs=256 "
                                   f"ib=1080 reloc=13 attrs=ec3 br={token*done:x} bv={token*done:x} "
                                   f"covered={1152*done} background={2944*done}")
                tail = end
        if line.startswith("M7 fault"):
            out.append(f"M7 layer attempts={layers} presented={layers} stale=0 skipped={0 if layers else 2} ccu=cc900db0")
            if r9:
                out.append(f"M7 pointer plane=1 swaps=1 mapped=1 clears=0 failures=0 moves=3 captures={layers} shown={layers} cpu=4 waited=900")
                out.append("M7 recovery op=6 planned=1 confirmed=1 path=3")
        out.append(line.replace("=277", f"={tail}") if tail > 277 else line)
        if r11 and line.startswith("M7 boot"):
            out.append("M7 gate initial=2 frames=14 seconds=17 updates=2 enabled=1")
        if r8 and line.startswith("M7 render"):
            bound = "fc00000" if tail > 277 else "0"
            error = 7 if r9 and tail > 277 else 0
            out.append(f"M7 cache8 uche=80080000 cche=1000 ways=800 aperture=0 prior=0 limit={bound} rejected=0 raster_error={error}")
    return ("\n".join(out)+"\n").encode()


def r12log(frames=2, connected=True):
    raw = (r7log(0, r11=True).decode().replace("rev=11", "rev=12").replace("270a235f", "270b235f")
           .replace("shared=79", "shared=10879").replace("pages=1110", "pages=11910")
           .replace("plane=1", "plane=0").replace("skipped=2", "skipped=1"))
    head, tail = raw.split("M7 raster8 stage=20 op=6", 1)
    rows = []
    panel = 2880*1920*4
    for event in (0, 1, 3, 2):
        ready, ws = int(event != 0), int(connected and event >= 2)
        shown = frames if event == 2 else 0
        count = ready+ws+shown
        ptr, wraps = 621, 0
        for _ in range(count):
            if ptr+238 > 8192:
                ptr, wraps = 0, wraps+1
            ptr += 90
        token = (0x3d120ace ^ count) if count else 0
        rows.append(f"M7 stream event={event} begin=621 tail={ptr} count={count} ready={ready} opened={ws} "
                    f"ws={ws} probe={ws} returned={ws} uploads=0 frames={shown} busy=12 "
                    f"bytes={(ready+shown)*panel+ws*16384} dirty={shown*panel} us={count} peak={ready} "
                    f"job={4 if shown else 3 if ws else ready} err=0 bad=0 rp={ptr*ready} wp={ptr*ready} "
                    f"marker={token:x} rb={token:x} seen={token:x} wraps={wraps} cpu=3")
    tail = tail.replace("=711", f"={ptr+90}").replace("=621", f"={ptr}")
    return (head+"\n".join(rows)+"\nM7 raster8 stage=20 op=6"+tail).encode()


def r13log(frames=2, connected=True, pointer=True):
    original = r12log(frames, connected).decode().replace("rev=12", "rev=13").replace("270b235f", "270c235f")
    out = []
    for line in original.splitlines():
        if line.startswith("M7 stream "):
            event = int(line.split()[2].split("=")[1])
            connected_now = int(connected and event >= 2)
            cursor = int(event == 2 and pointer)*frames
            if not connected:
                line = line.replace("opened=0 ws=0", "opened=69 ws=69")
            out.append(f"M7 access event={event} hello={connected_now} wshello={connected_now} "
                       f"polls={connected_now} live={connected_now} closes=0 requests={connected_now} "
                       f"replies={connected_now} checks={connected_now} errors=0 rc=0 cursor={cursor} "
                       f"cold=3 conflict=0 invalid=0 rotated=0 failed=0")
        out.append(line)
    return ("\n".join(out)+"\n").encode()


class Journal(unittest.TestCase):
    def r19_presentation(self):
        r = {k+"_history":[dict.fromkeys(GPU["FIELDS"][k].split(),0)]
             for k in ("backing","flip","blit","panel")}
        r["backing_history"][0].update(tile=3,eligible=3,linear=2,other=1,promoted=1,render=3,indices=2,six=1)
        r["flip_history"][0].update(posted=2,latched=1,pending=1)
        r["blit_history"][0].update(attempt=2,mask=3,status=4)
        r["panel_history"][0].update(cmdack=1)
        def validate():
            GPU["validate_presentation"](r,0,dict(event=0,frames=3),dict(targets=2,flips=1),
                dict(imported=3),dict(stores=3),dict(draws=3),dict(unchanged=0,publishus=10,wallus=20))
        validate()
        return r,validate

    def test_length_of_the_first_message(self):
        """27.3-0.0.23: one vote for CX or up to four behind the nine rows; the later messages go by the first."""
        size = GPU["table_words"]
        first = lambda words: dict(request=0x100000 | words << 8 | 15)
        self.assertEqual([size(first(n), [], 9, 85) for n in (41, 43, 45, 47)], [41, 43, 45, 47])
        self.assertEqual([size(first(n), [], 9, 85) for n in (40, 42, 49, 0)], [41]*4)
        self.assertEqual((size(dict(request=0x20a003), [first(47)], 9, 85), size(first(47), [], 9, 84), size(first(47), [], 9, 50)), (47, 41, 17))

    def test_shader_batches(self):
        names=GPU["FIELDS"]["shader"].split()
        line="M7 shader "+" ".join(f"{k}=11520" if k=="targetbytes" else f"{k}=1" for k in names)
        parse=GPU["parse"]
        more=["program","batch","yield","copykib"]
        for n in (0,1,4):
            row=parse(line+"".join(f" {k}={i+2}" for i,k in enumerate(more[:n])))
            row=row[1] if isinstance(row,tuple) else row
            self.assertEqual([row.get(k) for k in more],[2,3,4,5][:n]+[None]*(4-n))
        for tail in (" program=1 batch=1"," program=1 batch=1 yield=0"," program=1 yield=0 batch=1 copykib=3",
                     " program=1 batch=1 yield=0 copykib=-1"," program=1 batch=1 yield=0 copykib=3 more=1"):
            with self.assertRaises(ValueError):
                parse(line+tail)

    def test_images_in_place(self):
        good=dict(event=4,passes=3,loads=3,fills=1,images=5,stores=2,movedbytes=5*22118400,keptkib=108000,
                  gpuus=9000,checked=3,bad=0,off=0,rescued=1,denied=2,reasons=6,chains=3,chained=11,same=1,single=0)
        self.assertEqual(list(good),GPU["FIELDS"]["direct"].split())
        row=GPU["parse"]("M7 direct "+" ".join(f"{k}={v}" for k,v in good.items()))
        row=row[1] if isinstance(row,tuple) else row
        self.assertEqual({k:row[k] for k in good},good)
        check=GPU["validate_placed"]
        before=dict(good,event=3,passes=2,checked=1,reasons=2,chained=9)
        check(good,4,9000,1,before)
        check(dict(good,bad=1,off=1),4,9000,1,before)
        for k,v in (("event",5),("stores",4),("loads",36),("movedbytes",5*22118400+2),("movedbytes",12),
                    ("movedbytes",7*22118400),("gpuus",9001),("checked",4),("bad",1),("off",1),("rescued",3),
                    ("reasons",128),("reasons",4),("checked",2),("passes",1),("denied",1),
                    ("chains",12),("chained",49),("chained",2),("chained",8),("same",4),("same",0),("single",2)):
            with self.assertRaises(ValueError,msg=(k,v)):
                check(dict(good,**{k:v}),4,9000,1,before)
        with self.assertRaises(ValueError):
            check(good,4,9000,0)

    def test_r19_confirmed_flips(self):
        for key in ("latched","pending","posted","abandoned","postus","waitus"):
            r,validate=self.r19_presentation()
            r["flip_history"][0][key]+=25
            with self.assertRaises(ValueError):
                validate()

    def test_r19_store_receipts(self):
        for key in ("eligible","render","indices","six","nomatch","nomap","promoted","tile","bgra"):
            r,validate=self.r19_presentation()
            r["backing_history"][0][key]+=4
            with self.assertRaises(ValueError):
                validate()

    def test_r19_wake_blit(self):
        for key,value in (("mask",1),("attempt",4),("status",3),("mismatch",1)):
            r,validate=self.r19_presentation()
            r["blit_history"][0][key]=value
            with self.assertRaises(ValueError):
                validate()

    def test_r18_nested_context(self):
        row = dict(event=3, cr=0x250406, id0=0x7c017eba, id1=0x6000006f, id2=0x5222)
        second = dict(event=3)
        for i in range(2):
            route = dict(hits=1,slot=2,smr=0x80021de0,route=0x3000002,cbar=0x36b03,
                         aux=1,ctl=0,fsr=0,leaves=0,error=0)
            cb = dict(cb=107,attr=3,aux=1,ctl=1,tcr=0x20060,fault=0,bytes=66486272,
                      level=1,walk=2,why=0,denied=0)
            row.update({k+str(i): v for k,v in route.items()})
            second.update({k+str(i): v for k,v in cb.items()})
        d = dict(route=2, room=2, proof=31, sids=0x44)
        verify=GPU["validate_apps"]
        verify(row,d,3,second)
        for k,v in (("attr1",2),("cb0",3),("fault0",2),("event",2),("walk1",1),
                    ("bytes0",22118400),("denied1",1),("why0",7)):
            with self.assertRaises(ValueError):
                verify(row,d,3,{**second,k:v})
        with self.assertRaises(ValueError):
            verify(row,d,3)

    def test_r18_v12_mixer_selection(self):
        v=GPU["validate_mixer"]
        m=dict(event=2,active=3,bg0=0xc0c0,bg1=0xc0c0,src0=0x4140,src1=0x4140,
               used0=16,used1=16,mode=1,stage=5,pipes=0x30000)
        d=dict(route=2)
        v(m,d,2)
        for k,val in (("active",1),("pipes",0x30001),("src0",0xc000),("bg0",0),("mode",2),
                      ("stage",4),("used0",24),("used1",1)):
            with self.assertRaises(ValueError):
                v({**m,k:val},d,2)
        v(dict(m,mode=2,stage=1,used0=1,used1=1,bg0=0xc040,bg1=0xc041,
               src0=0xc040,src1=0xc041),d,2)

    def test_r17_apps_requires_both_display_streams(self):
        row = dict(event=3, cr=0x250406, id0=0x7c017eba, id1=0x6000006f, id2=0x5222)
        for i in range(2):
            route = dict(hits=1, slot=184+i, smr=0x80001de0+2*i, route=3, cbar=0x1f300,
                         aux=1, ctl=0, fsr=0x200, leaves=0, error=0)
            row.update({k+str(i): v for k, v in route.items()})
        path = dict(route=2, proof=31, sids=0x22)
        verify = GPU["validate_apps"]
        verify(row, path, 3)
        for key, value in (("event", 1), ("smr0", 0x80001420), ("hits1", 2), ("slot0", 186),
                           ("route1", 0x20000), ("ctl0", 1), ("fsr0", 2), ("cbar1", 0)):
            with self.assertRaises(ValueError):
                verify({**row,key:value}, path, 3)
        with self.assertRaises(ValueError):
            verify(row, dict(path, proof=7), 3)
        verify(dict(row,ctl1=1,leaves1=2),dict(path,sids=0x32),3)
        with self.assertRaises(ValueError):
            verify(dict(row,ctl1=1,leaves1=1),dict(path,sids=0x32),3)

    def test_r15_distinguishes_dpu_render_and_shutdown(self):
        rows = []
        raw = r13log().decode().replace("rev=13", "rev=15").replace("270c235f", "270e235f")
        for line in raw.replace("pages=11910", "pages=28110").replace("job=4 ", "job=11 ").splitlines():
            if line.startswith("M7 access "):
                event = int(line.split()[2].split("=")[1])
                n = 2 if event == 2 else 0
                rows.extend([
                    f"M7 dpu event={event} revision={0xc0020000} proof=7 room=2 sids=221 walk=0 "
                    f"layout=196608 fmt=145407 route=2 reason=0 moves={n} hidden=0 restored=0 lost=0 "
                    f"targets={n} flips={n} latchus=0",
                    f"M7 native event={event} draws=0 clears=0 drawtest=0 drawack=0 nativeus=0 "
                    "fetchus=0 diffus=0 packus=0",
                    f"M7 panel event={event} mapped=1 published=0 erases=0 traffic=0 panelus=0 "
                    "checkfill=0 checkcopy=0 cmdack=0",
                    f"M7 work event={event} round=0 partial=0 unchanged=0 framebytes={n*2880*1920*4} "
                    "blends=0 blendbytes=0 softcursor=0 copies=0 fills=0 blitus=0 legacyrender=8 "
                    "legacycompute=1 legacyblit=0 stageus=0 frameus=0 blendus=0 publishus=0 wallus=0 peakus=0"])
            rows.append(line)
        data = ("\n".join(rows)+"\n").encode()
        fat = ring(43, evidence=0x270e235f)
        r = decode(data, fat)
        self.assertTrue(r["dpu_latch_verified"] and r["hardware_cursor_verified"])
        self.assertFalse(r["full_metal_rendering_verified"] or r["native_draw_probe_verified"])
        live = decode(data[:data.index(b"M7 dpu event=2")], fat)
        self.assertEqual(live["live_checkpoint"]["jobs"], 2)
        self.assertFalse(live["controlled_recovery_verified"])
        for a,b in ((b"flips=2",b"flips=3"), (b"route=2",b"route=1"),
                    (b"drawack=0",b"drawack=1"), (b"diffus=0",b"diffus=5"),
                    (b"pages=28110",b"pages=11910")):
            with self.assertRaises(ValueError):
                decode(data.replace(a,b),fat)

    def test_r14_separates_frame_copy_from_gpu_output(self):
        lines = []
        for row in r13log().decode().replace("rev=13", "rev=14").replace("270c235f", "270d235f").splitlines():
            if row.startswith("M7 access "):
                event = int(row.split()[2].split("=")[1])
                frames = 2 if event == 2 else 0
                lines.append(f"M7 panel event={event} mapped=0 published=0 erases=0 traffic=0 panelus=0 "
                             "checkfill=0 checkcopy=0 cmdack=0")
                lines.append(f"M7 work event={event} round=0 partial=0 unchanged={frames} "
                             f"framebytes={frames*2880*1920*4} blends=0 blendbytes=0 softcursor=0 "
                             "copies=0 fills=0 blitus=0 legacyrender=8 legacycompute=1 legacyblit=0 "
                             "stageus=0 frameus=0 blendus=0 publishus=0 wallus=0 peakus=0")
            lines.append(row)
        raw = ("\n".join(lines)+"\n").encode()
        result = decode(raw, ring(43, evidence=0x270d235f))
        self.assertTrue(result["windowserver_transfer_verified"])
        self.assertTrue(result["cursor_compatible_frame_verified"])
        self.assertEqual((result["gpu_main_frames"], result["skipped_unchanged"]), (2, 2))
        self.assertFalse(any(result[k] for k in ("gpu_panel_fence_verified", "gpu_cursor_composition_verified",
                                                "metal_buffer_blit_verified", "metal_command_probe_verified",
                                                "full_metal_rendering_verified", "metal")))
        with tempfile.TemporaryDirectory() as temp:
            d = Path(temp)
            (d / "surface-m7-r14.log").write_bytes(raw.replace(b"session=2b", b"session=2a"))
            (d / "surface-m7-r14-0001.log").write_bytes(raw)
            last = d / "surface-m7-r14-0002.log"
            last.write_bytes(raw.replace(b" round=0", b" round=1"))
            fat = ring(42, 43, evidence=0x270d235f)
            batch = GPU["latest_desktop"](d, fat)
            self.assertTrue(batch["complete"])
            self.assertFalse(batch["gpu_restart_verified"])
            self.assertEqual(batch["completed_totals"]["gpu_main_frames"], 4)
            last.write_bytes(raw[:raw.index(b"M7 drain")].replace(b" round=0", b" round=1"))
            batch = GPU["latest_desktop"](d, fat)
            self.assertFalse(batch["complete"])
            self.assertEqual(batch["completed_totals"]["gpu_main_frames"], 2)
            with self.assertRaises(ValueError):
                GPU["latest_desktop"](d, ring(44, evidence=0x270d235f))
        for old, new in ((b"mapped=0", b"mapped=1"), (b"published=0", b"published=2"),
                         (b"blends=0", b"blends=1"), (b"partial=0", b"partial=1"),
                         (b"framebytes=44236800", b"framebytes=0"), (b"cmdack=0", b"cmdack=1"),
                         (b"wallus=0", b"wallus=1"), (b"checkcopy=0", b"checkcopy=1")):
            with self.subTest(new=new), self.assertRaises(ValueError):
                decode(raw.replace(old, new, 1))
        for label in (b"M7 work", b"M7 panel"):
            self.assertEqual(decode(raw[:raw.index(label)])["status"], "incomplete")
            with self.assertRaises(ValueError):
                decode(b"".join(row for row in raw.splitlines(True) if not row.startswith(label)))

    def test_authorized_client_and_cursor(self):
        for frames in (0, 2, 275):
            for connected in (False, True):
                for pointer in (False, True):
                    raw = r13log(frames, connected, pointer)
                    result = decode(raw, ring(43, evidence=0x270c235f))
                    self.assertEqual(result["ws_handshake_verified"], connected)
                    self.assertEqual(result["plugin_connected"], connected)
                    self.assertEqual(result["windowserver_transfer_verified"], bool(frames))
                    self.assertEqual(result["cursor_compatible_frame_verified"], bool(frames and pointer))
                    self.assertEqual(result["hybrid_acceleration_verified"], bool(frames and connected))
                    self.assertEqual(result["status"] == "hybrid-transfer-verified", bool(frames and connected))
                    self.assertFalse(result["metal"])
                    self.assertEqual(result["metal_connection"], "verified" if connected else "no-windowserver-handshake")
        denied = r12log(0, False).replace(b"opened=0 ws=0", b"opened=86 ws=69")
        self.assertFalse(decode(denied)["plugin_connected"])

    def test_access_rejects_missing_receipts(self):
        raw = r13log()
        for a, b in ((b"wshello=1", b"wshello=0"), (b"cursor=2", b"cursor=3"),
                     (b"replies=1", b"replies=0"), (b"checks=1", b"checks=0"),
                     (b"polls=1", b"polls=0"), (b"access event=3", b"access event=0")):
            self.assertIn(a, raw)
            with self.subTest(field=a), self.assertRaises(ValueError):
                decode(raw.replace(a, b))
        with self.assertRaises(ValueError):
            decode(b"".join(line for line in raw.splitlines(True) if not line.startswith(b"M7 access")))
        self.assertFalse(decode(raw.split(b"M7 stream event=2")[0])["hybrid_acceleration_verified"])
        self.assertFalse(decode(raw, ring(43, evidence=0x270b235f))["hybrid_acceleration_verified"])

    def test_stream_receipts(self):
        for n in (0, 1, 2, 275, 2048):
            for connected in (False, True):
                raw = r12log(n, connected)
                r = decode(raw, ring(43, evidence=0x270b235f))
                self.assertEqual(r["stream_history"][-1]["busy"], 12)
                self.assertEqual(r["system_metal_upload_verified"], connected)
                self.assertEqual(r["windowserver_transfer_verified"], bool(n))
                self.assertEqual(r["hybrid_acceleration_verified"], bool(n and connected))
                self.assertTrue(r["controlled_recovery_verified"])
                self.assertFalse(r["metal"])
        self.assertFalse(decode(r12log().replace(b"returned=1", b"returned=2"))["system_metal_upload_verified"])
        self.assertFalse(decode(r12log(), ring(43, evidence=0x270a235f))["hybrid_acceleration_verified"])

    def test_stream_no_false_success(self):
        raw = r12log()
        for a, b in ((b"marker=3d12", b"marker=3d13"), (b"event=3 begin", b"event=2 begin"),
                     (b"probe=1", b"probe=0"), (b"ws=1", b"ws=0"), (b"dirty=44236800", b"dirty=1"),
                     (b"wraps=0", b"wraps=1"), (b"shared=10879", b"shared=79"),
                     (b"job=4 err=0", b"job=4 err=4"), (b"ready=1", b"ready=0")):
            self.assertIn(a, raw)
            with self.subTest(field=a), self.assertRaises(ValueError):
                decode(raw.replace(a, b))
        self.assertFalse(decode(raw.split(b"M7 stream event=2")[0])["hybrid_acceleration_verified"])
        with self.assertRaises(ValueError):
            decode(b"".join(x for x in raw.splitlines(True) if not x.startswith(b"M7 stream")))

    def test_r11_triangle(self):
        for retry in (True, False):
            raw = r7log(0, retry=retry, r11=True)
            report = decode(raw, ring(43, evidence=0x270a235f))
            self.assertEqual(report["status"], "snapmetal-offscreen-verified")
            self.assertTrue(report["metal_offscreen_verified"] and report["controlled_recovery_verified"])
            self.assertFalse(report["metal"] or report["desktop_layer_verified"])
            self.assertEqual(report["result"]["wptr"], 711 + retry*123)
            self.assertFalse(decode(raw.split(b"M7 triangle", 1)[0])["metal_offscreen_verified"])
            self.assertEqual(decode(raw, ring(43, evidence=0x2709235f))["status"], "efi-mismatch")
            for before, after in ((b"covered=1152", b"covered=1151"), (b"attrs=ec3", b"attrs=e43"),
                                  (b"44070031", b"44070041"), (b"build=1e80bb6e", b"build=0"),
                                  (b"ib=1080", b"ib=1079"), (b"mid=ffff4020", b"mid=ff497acd"),
                                  (b"op=7", b"op=4"), (b"bv=0", b"bv=1")):
                with self.subTest(before=before), self.assertRaises(ValueError):
                    decode(raw.replace(before, after))
            with self.assertRaises(ValueError):
                decode(b"".join(line for line in raw.splitlines(True) if not line.startswith(b"M7 triangle")))

    def test_r10_gate(self):
        raw = r7log(0, r9=True).replace(b"rev=9", b"rev=10").replace(b"2708235f", b"2709235f")
        boot, tail = raw.split(b"\n", 1)
        boot += b"\n"
        self.assertEqual(decode(boot)["status"], "incomplete")
        cpu = boot+b"M7 gate initial=2 frames=2 seconds=75 updates=0 enabled=0\n"
        report = decode(cpu, ring(43, evidence=0x2709235f))
        self.assertEqual(report["status"], "cpu-only")
        self.assertFalse(report["controlled_recovery_verified"] or report["hardware_2d_verified"])
        gate = b"M7 gate initial=2 frames=14 seconds=17 updates=2 enabled=1\n"
        self.assertTrue(decode(boot+gate+tail)["controlled_recovery_verified"])
        for invalid in (raw, cpu+tail, cpu.replace(b"enabled=0", b"enabled=1"),
                        boot+gate.replace(b"frames=14", b"frames=11")+tail,
                        boot+gate.replace(b"seconds=17", b"seconds=16")+tail,
                        boot+gate.replace(b"updates=2", b"updates=1")+tail):
            with self.assertRaises(ValueError):
                decode(invalid)

    def test_r9_recovery(self):
        for retry in (False, True):
            for jobs in (0, 1, 8):
                raw = r7log(jobs, r9=True, retry=retry)
                report = decode(raw, ring(43, evidence=0x2708235f))
                self.assertTrue(report["controlled_recovery_verified"] and report["pixel_error_recovered"])
                self.assertTrue(report["hardware_2d_verified"])
                self.assertEqual(report["desktop_layer_verified"], bool(jobs))
                self.assertEqual(report["raster_history"][-1]["operation"], "recovery-copy")
                self.assertFalse(decode(raw[:raw.index(b"M7 recovery")])["controlled_recovery_verified"])

    def test_r9_preserve_cpu(self):
        raw = r7log(0, r9=True).replace(b"plane=1", b"plane=0").replace(b"skipped=2", b"skipped=1")
        raw = raw.replace(b"swaps=1 mapped=1", b"swaps=0 mapped=0").replace(b"waited=900", b"waited=0")
        self.assertFalse(decode(raw)["desktop_layer_verified"])
        for tail in (b"stale=1 skipped=0", b"stale=0 skipped=3"):
            raw = r7log(1, r9=True).replace(b"presented=1 stale=0 skipped=0", b"presented=0 "+tail)
            report = decode(raw.replace(b"shown=1", b"shown=0"))
            self.assertFalse(report["desktop_layer_verified"])
            self.assertTrue(report["controlled_recovery_verified"])

    def test_r9_reject_false_recovery_or_pointer(self):
        raw = r7log(r9=True)
        for old, new in ((b"shown=1", b"shown=0"), (b"plane=1", b"plane=0"), (b"mapped=1", b"mapped=0"),
                         (b"captures=1", b"captures=0"), (b"confirmed=1", b"confirmed=0"),
                         (b"planned=1", b"planned=0"), (b"path=3", b"path=1"), (b"event=3 path=3", b"event=3 path=2"),
                         (b"op=6", b"op=4"), (b"got=ff13c8b2", b"got=ff13c8b3"), (b"errors=1", b"errors=2"),
                         (b"at=0 want=ff", b"at=1 want=ff"), (b"rb=51060ace", b"rb=0"), (b"raster_error=7", b"raster_error=0"),
                         (b"released=1", b"released=0"), (b"routes=7", b"routes=3"), (b"rejected=0", b"rejected=100")):
            with self.subTest(old=old), self.assertRaises(ValueError):
                self.assertIn(old, raw)
                decode(raw.replace(old, new))

    def test_r8_paths(self):
        for retry in (False, True):
            for layers in (0, 8):
                raw = r7log(layers, r8=True, retry=retry)
                report = decode(raw, ring(43, evidence=0x2707235f))
                self.assertEqual(report["rectangle_path"], "textured" if retry else "solid")
                self.assertTrue(report["hardware_2d_verified"] and not report["metal"])
                self.assertEqual(report["desktop_layer_verified"], bool(layers))
                self.assertEqual(decode(raw, ring(43, evidence=0x2706235f))["status"], "efi-mismatch")
                self.assertEqual(decode(raw[:raw.index(b"M7 raster8")])["status"], "incomplete")

    def test_r8_reject_unsafe_retry(self):
        raw = r7log(r8=True, retry=True)
        for old, new in ((b"guards=0", b"guards=1"), (b"rb=51010ace", b"rb=0"),
                         (b"changed=0", b"changed=1"), (b"errors=4096", b"errors=0"),
                         (b"op=5", b"op=1"), (b"why=7", b"why=4"), (b"end=517", b"end=516"),
                         (b"rb=51050ace", b"rb=0"), (b"rp=394 wp=394", b"rp=393 wp=394")):
            with self.subTest(old=old), self.assertRaises(ValueError):
                self.assertIn(old, raw)
                decode(raw.replace(old, new))

    def test_r8_reject_incomplete_cache_evidence(self):
        raw = r7log(r8=True)
        for old, new in ((b"uche=80080000", b"uche=0"), (b"limit=fc00000", b"limit=0"),
                         (b"ways=800", b"ways=0"), (b"aperture=0", b"aperture=1000"),
                         (b"rb=51020ace", b"rb=51010ace"), (b"mid=ff497acd", b"mid=0"),
                         (b"opaque=4096", b"opaque=4095"), (b"rb=51040acf zero=0", b"rb=51040acf zero=1"),
                         (b"path=1", b"path=3"), (b"raster8", b"raster")):
            with self.subTest(old=old), self.assertRaises(ValueError):
                self.assertIn(old, raw)
                decode(raw.replace(old, new))

    def test_r8_pixel_failure_shutdown(self):
        raw = r7log(r8=True, retry=True)
        start = raw.index(b"M7 raster8 stage=20 op=5 index=0 done=1")
        stop = raw.index(b"M7 engine stage=20 event=7")
        failed = raw[start:raw.index(b"\n", start)].replace(b"why=0", b"why=7").replace(b"errors=0", b"errors=1")
        failed = failed.replace(b"want=0 got=0", b"want=ff1b2345 got=ff000000")
        end = raw[stop:].replace(b"=787", b"=517").replace(b"stage=22", b"stage=21").replace(b"pass=1", b"pass=0")
        end = end.replace(b"path=1", b"path=3").replace(b"raster_error=0", b"raster_error=7")
        end = end.replace(b"attempts=1 presented=1", b"attempts=0 presented=0")
        data = raw[:start]+failed+b"\n"+end
        d = decode(data)
        self.assertTrue(d["pixel_error_recovered"] and d["pixel_readback_verified"])
        self.assertFalse(d["hardware_2d_verified"] or d["desktop_layer_verified"] or d["offscreen"])
        for old, new in ((b"released=1", b"released=0"), (b"sync=3", b"sync=1"), (b"rb=51050ace", b"rb=0")):
            with self.subTest(old=old), self.assertRaises(ValueError):
                decode(data.replace(old, new))

    def test_r8_configuration_failure_cleanup(self):
        raw = r7log(0, r8=True)
        end = raw[raw.index(b"M7 engine stage=20 event=7"):].replace(b"=574", b"=277")
        end = end.replace(b"stage=22", b"stage=21").replace(b"pass=1", b"pass=0")
        end = end.replace(b"limit=fc00000", b"limit=0").replace(b"raster_error=0", b"raster_error=8")
        data = raw[:raw.index(b"M7 raster8")] + end.replace(b"path=1", b"path=4")
        report = decode(data)
        self.assertTrue(report["setup_error_recovered"] and report["pixel_readback_verified"])
        self.assertFalse(report["offscreen"] or report["hardware_2d_verified"] or report["desktop_layer_verified"])
        for old, new in ((b"path=4", b"path=3"), (b"reset=1", b"reset=0"), (b"raster_error=8", b"raster_error=0")):
            with self.subTest(old=old), self.assertRaises(ValueError):
                decode(data.replace(old, new))

    def test_r7_passes(self):
        for n in (0, 1, 8):
            raw = r7log(n)
            report = decode(raw, ring(43, evidence=0x2706235f))
            self.assertEqual(report["status"], "2d-render-verified")
            self.assertTrue(report["hardware_2d_verified"] and report["offscreen"])
            self.assertEqual(report["desktop_layer_verified"], bool(n))
            self.assertEqual(report["boot"]["sqe"], 119828)
            self.assertEqual(report["raster_history"][-1]["sqe"], 0xab)
            self.assertFalse(report["metal"])
            self.assertEqual(decode(raw, ring(43, evidence=0x2705235f))["status"], "efi-mismatch")

    def test_r7_reject_bad_evidence(self):
        raw = r7log()
        for old, new in ((b"op=1", b"op=2"), (b"index=1 done", b"index=2 done"),
                         (b"begin=277", b"begin=278"), (b"end=373", b"end=371"),
                         (b"mark=3", b"mark=0"), (b"pipe=0", b"pipe=10"), (b"hw=0", b"hw=2"),
                         (b"guards=0", b"guards=2"), (b"errors=0", b"errors=1"),
                         (b"changed=0", b"changed=1"), (b"checked=4096", b"checked=4095"),
                         (b"presented=1", b"presented=0"), (b"ccu=cc900db0", b"ccu=0"),
                         (b"shared=79", b"shared=72"), (b"pages=1110", b"pages=1103"),
                         (b"want=0", b"want=123"), (b"seen=51010ace", b"seen=51020ace")):
            with self.subTest(old=old), self.assertRaises(ValueError):
                self.assertIn(old, raw)
                decode(raw.replace(old, new))

    def test_r7_skip_stale_and_incomplete(self):
        raw = r7log()
        stale = raw.replace(b"presented=1 stale=0", b"presented=0 stale=1")
        report = decode(stale)
        self.assertTrue(report["hardware_2d_verified"])
        self.assertFalse(report["desktop_layer_verified"])
        mid = decode(raw[:raw.index(b"M7 raster stage=20 op=2 index=0 done=1")])
        self.assertEqual(mid["status"], "incomplete")
        self.assertEqual(mid["raster_history"][-1]["operation"], "texture-copy")
        self.assertFalse(mid["hardware_2d_verified"])
        with self.assertRaises(ValueError):
            decode(b"\n".join(x for x in raw.split(b"\n") if not x.startswith(b"M7 raster")))

    def test_r7_shutdown_required(self):
        raw = r7log().replace(b"stage=22", b"stage=21").replace(b"pass=1", b"pass=0")
        raw = raw.replace(b"restore=1", b"restore=0").replace(b"released=1", b"released=0")
        raw = raw.replace(b"why=0 us=5", b"why=13 us=5").replace(b"sync=3 banks=3", b"sync=1 banks=1")
        d = decode(raw)
        self.assertEqual(d["drain_error"], "detach")
        self.assertFalse(d["offscreen"] or d["hardware_2d_verified"] or d["desktop_layer_verified"])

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

    def test_r22_distinguishes_idle_ack_from_halt(self):
        keys = GPU["FIELDS"]["drain"].split()+GPU["BUS20"]+GPU["BUS21"]+GPU["BUS22"]
        for order in (1, 3):
            history = []
            for event in range(1, 6):
                row = dict.fromkeys(keys, 0)
                row.update(event=event, path=3, us=event, sqe0=1, sqe1=1,
                           stable=2 if event>=3 else 0, reset=int(event>=4))
                if event>=2:
                    row.update(order=order, initialack=3)
                    if order==3:
                        row.update(afterack=3, preack=3, clear=3, postack=3 if event>=3 else 0)
                    else:
                        row.update(client=1, arbiter=2, latch=3)
                if event>=3:
                    row.update(gx_off=3, rpmh=15)
                if event==5:
                    row.update(routes=7, sync=3, banks=3)
                history.append(row)
            verify = GPU["verify_drain"]
            verify(history, [dict(busy=1)], path=3)
            for key, value in (("postreq",1),("postack",2),("prepower",3),("gxack",1),
                               ("latch",3 if order==3 else 0),("preack",0xffffffff)):
                corrupt = [dict(row) for row in history]
                for row in corrupt[1:]:
                    row[key]=value
                with self.subTest(order=order,field=key), self.assertRaises(ValueError):
                    verify(corrupt, [dict(busy=1)], path=3)

    def test_repeated_residency_rounds(self):
        rounds, check = GPU["residency_rounds"], GPU["validate_residency"]
        good = dict(cold0=44687, hot0=4739, after0=8750, cold1=37136, hot1=3437, after1=5209)
        slow = dict(good, after0=24375)        # the rc3 run: 24.4 us where 22.3 us were allowed
        def cache(tests, timing, method, control=0, stale=0, other=0):
            resident = sum(1 << i for i in range(2) if timing["after%d" % i] <= timing["cold%d" % i]//2)
            return dict(timing, tests=tests, control=control, stale=stale, other=other, proven=int(method != 0),
                        method=method, resident=resident if tests else 0)
        # Before rc4 one attempt of two rounds, whatever its outcome.
        for tests, ok in ((0, True), (2, True), (4, False), (6, False)):
            self.assertEqual(rounds(cache(tests, good, 2 if tests else 0), 33), ok)
        self.assertTrue(rounds(cache(2, slow, 0), 33))
        # rc4: proven after one, two or three attempts.
        for tests in (2, 4, 6):
            self.assertTrue(rounds(cache(tests, good, 2), 34))
            check(cache(tests, good, 2), 34)
        with self.assertRaises(ValueError):
            check(cache(4, good, 2), 33)
        # Unproven by timing alone only after all three attempts.
        for tests, ok in ((2, False), (4, False), (6, True)):
            self.assertEqual(rounds(cache(tests, slow, 0), 34), ok)
        check(cache(6, slow, 0), 34)
        # Stale controls end the check at once, and are never repeated.
        self.assertTrue(rounds(cache(2, slow, 0, stale=4096), 34))
        self.assertTrue(rounds(cache(2, good, 1, control=4096), 34))
        for tests in (4, 6):
            self.assertFalse(rounds(cache(tests, slow, 0, stale=4096), 34))
            self.assertFalse(rounds(cache(tests, good, 1, control=4096), 34))
        for tests in (1, 3, 5, 8):
            self.assertFalse(rounds(cache(tests, good, 2), 34))
        self.assertTrue(rounds(cache(0, dict.fromkeys(good, 0), 0), 34))

    def test_native_route_records(self):
        names = GPU["FIELDS"]["kmd"].split()
        record = GPU["native_record"]
        def row(**changed):
            return {**dict.fromkeys(names, 0), **changed}
        opened = dict(state=1, writes=111)
        busy = dict(opened, maps=5, unmaps=2, pages=40, submits=7, done=7, calls=19, us=9000, peak=2500)
        failed = dict(busy, submits=8, calls=147, fail=34, rp=700, wp=783, status=4, seq=8, bv=8)
        # A session: no window, the window, work, more work, a failure that stays.
        result = {}
        for values in (row(), row(), row(**opened), row(**busy), row(**dict(busy, submits=8, calls=147)),
                       row(**failed), row(**failed)):
            record(result, values, 36)
        self.assertEqual(result["native_route"]["fail"], 34)
        # Refused before anything was linked, and a failed opening.
        for values in (row(state=2), row(fail=22, rp=5, wp=5), row(fail=23, writes=40)):
            record({}, values, 36)
        with self.assertRaises(ValueError):
            record({}, row(), 35)
        bad = [row(state=3), row(maps=1), row(state=2, writes=3), row(state=2, fail=22), row(fail=32),
               row(**dict(opened, writes=110)), row(**dict(opened, fail=22)), row(**dict(busy, done=8)),
               row(**dict(busy, done=5)), row(**dict(busy, calls=5)), row(**dict(busy, calls=1025)),
               row(**dict(busy, unmaps=6)), row(**dict(busy, pages=0x3ff01)), row(**dict(busy, maps=2, pages=1)),
               row(**dict(busy, peak=9001)), row(**dict(busy, peak=0)), row(**dict(busy, rp=3)),
               row(**dict(busy, bv=1)), row(**dict(busy, seq=7)), row(**dict(busy, fail=36)),
               row(**dict(failed, done=8)), row(**dict(failed, rp=8192)), row(**dict(failed, seq=9))]
        for values in bad:
            with self.assertRaises(ValueError, msg=values):
                record({}, values, 36)
        # Between two records nothing falls, and nothing moves after a failure.
        for first, second in ((busy, dict(busy, submits=6, done=6)), (busy, dict(busy, us=8000)),
                              (busy, dict(busy, maps=4)), (opened, {}), (busy, dict(busy, state=2)),
                              (failed, dict(failed, maps=6)), (failed, dict(failed, fail=32)),
                              (failed, dict(failed, stamp=8))):
            result = {}
            record(result, row(**first), 36)
            with self.assertRaises(ValueError, msg=second):
                record(result, row(**second), 36)

    def test_native_stage_records(self):
        """rc7: the opening in stages, and frames with only some of their parts."""
        names = GPU["FIELDS"]["kmd"].split()+["stages", "parts"]
        record = GPU["native_record"]
        line = "M7 kmd "+" ".join(n+"=0" for n in names)
        self.assertEqual(GPU["parse"](line)[1]["parts"], 0)
        self.assertNotIn("stages", GPU["parse"](line.rsplit(" stages=", 1)[0])[1])
        with self.assertRaises(ValueError):
            GPU["parse"](line.rsplit(" parts=", 1)[0])
        self.assertEqual([GPU["native_writes"](m) for m in (0, 6, 0x3fe, 0x2fe, 0x0e)], [0, 0, 111, 57, 20])
        def row(**changed):
            return {**dict.fromkeys(names, 0), **changed}
        tables = dict(stages=2, parts=15)
        linked = dict(state=1, stages=6, parts=0)
        working = dict(linked, parts=3, maps=2, pages=8, submits=3, done=3, calls=6, us=900, peak=400)
        groups = dict(working, stages=0x2fe, writes=57, parts=15, submits=9, done=9, calls=18, us=2700, peak=400)
        result = {}
        for values in (row(), row(**tables), row(**linked), row(**working), row(**groups), row(**groups)):
            record(result, values, 37)
        self.assertEqual(result["native_route"]["stages"], 0x2fe)
        # A group that failed: its writes are counted or not, its bit is never set.
        for values in (row(**dict(groups, fail=24, writes=111, rp=5, wp=5)), row(**dict(groups, fail=23, rp=5, wp=5)),
                       row(**dict(linked, fail=23)), row(stages=2, fail=22, rp=1, wp=1), row(state=2), row(parts=7)):
            record({}, values, 37)
        # The records of rc6 and rc7 are not taken for each other.
        with self.assertRaises(ValueError):
            record({}, row(), 36)
        with self.assertRaises(ValueError):
            record({}, {k: 0 for k in GPU["FIELDS"]["kmd"].split()}, 37)
        bad = [row(stages=1), row(stages=0x400), row(stages=4), row(stages=8), row(stages=10), row(parts=16),
               row(state=1, stages=2), row(stages=6), row(state=2, stages=2), row(**dict(groups, writes=56)),
               row(**dict(groups, writes=58)), row(**dict(groups, writes=112, fail=24)), row(**dict(tables, maps=1)),
               row(**dict(linked, writes=20))]
        for values in bad:
            with self.assertRaises(ValueError, msg=values):
                record({}, values, 37)
        # rc8: the skipped stage is never done; the others as before.
        with self.assertRaises(ValueError):
            record({}, row(**groups), 38)
        record({}, row(**dict(groups, stages=0x37e, writes=109)), 38)
        record({}, row(**dict(linked, stages=0x7e, writes=53, parts=15)), 38)
        # rc9: stages 10 and 11, with what their registers held before.
        late = names+GPU["NATIVE_BEFORE"]
        line9 = "M7 kmd "+" ".join(n+"=0" for n in late)
        self.assertEqual(GPU["parse"](line9)[1]["ccu"], 0)
        self.assertEqual([GPU["native_writes"](m) for m in (0x400, 0x800, 0xf7e)], [6, 1, 116])
        def row9(**changed):
            return {**dict.fromkeys(late, 0), **changed}
        full = dict(working, stages=0xf7e, writes=116, parts=15, grasbv=1, grasbr=120, ccunc=2, spnc=3, ccu=4)
        for values in (row9(), row9(**linked), row9(**dict(working, stages=0x47e, writes=59, grasbv=1, ccunc=2)), row9(**full)):
            record({}, values, 39)
        with self.assertRaises(ValueError):
            record({}, row9(), 38)
        with self.assertRaises(ValueError):
            record({}, row(), 39)
        for values in (row9(**dict(linked, ccunc=5)), row9(**dict(working, stages=0x47e, writes=59, ccu=4)),
                       row9(**dict(full, stages=0xffe)), row9(**dict(full, writes=117)), row9(**dict(full, stages=0x1f7e))):
            with self.assertRaises(ValueError, msg=values):
                record({}, values, 39)
        # rc10: what the registers read back, and frames that keep the caches.
        later = late+GPU["NATIVE_AFTER"]
        line10 = "M7 kmd "+" ".join(n+"=0" for n in later)
        self.assertEqual(GPU["parse"](line10)[1]["rccu"], 0)
        with self.assertRaises(ValueError):
            GPU["parse"](line10.rsplit(" rccu=", 1)[0])
        def row10(**changed):
            return {**dict.fromkeys(later, 0), **changed}
        read = dict(full, rgrasbv=120, rgrasbr=120, rccunc=54, rcmpnc=0x20006, rspnc=0x3026, rtplnc=198, rccu=0x60, miss=1)
        for values in (row10(), row10(**linked), row10(**dict(working, parts=31)), row10(**read), row10(**dict(read, parts=17))):
            record({}, values, 40)
        with self.assertRaises(ValueError):
            record({}, row9(), 40)
        with self.assertRaises(ValueError):
            record({}, row10(), 39)
        with self.assertRaises(ValueError):
            record({}, row9(**dict(working, parts=31)), 39)
        for values in (row10(**dict(linked, rccunc=5)), row10(**dict(working, stages=0x47e, writes=59, rccu=4)),
                       row10(**dict(working, parts=32))):
            with self.assertRaises(ValueError, msg=values):
                record({}, values, 40)
        # rc14: the client's own pages as buffers.
        lent = later+GPU["NATIVE_BORROW"]
        line14 = "M7 kmd "+" ".join(n+"=0" for n in lent)
        self.assertEqual(GPU["parse"](line14)[1]["snooped"], 0)
        with self.assertRaises(ValueError):
            GPU["parse"](line14.rsplit(" snooped=", 1)[0])
        def row14(**changed):
            return {**dict.fromkeys(lent, 0), **changed}
        for values in (row14(), row14(**read), row14(**dict(working, borrow=1, borrowed=3, syncs=40)),
                       row14(**dict(working, borrow=2, borrowed=3, snooped=2)), row14(**dict(working, borrowed=3, syncs=40, snooped=2))):
            record({}, values, 44)
        with self.assertRaises(ValueError):
            record({}, row10(), 44)
        with self.assertRaises(ValueError):
            record({}, row14(), 43)
        for values in (row14(**dict(working, borrow=4)), row14(**dict(working, borrow=1, syncs=1)),
                       row14(**dict(working, borrow=2, snooped=1)), row14(**dict(working, borrow=2, borrowed=1, snooped=working["maps"]+1))):
            with self.assertRaises(ValueError, msg=values):
                record({}, values, 44)
        result = {}
        record(result, row14(**dict(working, borrow=1, borrowed=3, syncs=40)), 44)
        with self.assertRaises(ValueError):
            record(result, row14(**dict(working, borrow=1, borrowed=2, syncs=40)), 44)
        # rc15: WindowServer as the client of the route.
        routed = lent+GPU["NATIVE_ROUTE"]
        line15 = "M7 kmd "+" ".join(n+"=0" for n in routed)
        self.assertEqual(GPU["parse"](line15)[1]["most"], 0)
        with self.assertRaises(ValueError):
            GPU["parse"](line15.rsplit(" most=", 1)[0])
        def row15(**changed):
            return {**dict.fromkeys(routed, 0), **changed}
        desk = dict(working, opens=1, most=8)
        for values in (row15(), row15(**desk), row15(**dict(desk, route=2, desktop=1, borrow=2, borrowed=3, snooped=2)),
                       row15(**dict(desk, route=1, opens=4, most=0x3ff00))):
            record({}, values, 45)
        with self.assertRaises(ValueError):
            record({}, row14(), 45)
        with self.assertRaises(ValueError):
            record({}, row15(), 44)
        for values in (row15(**dict(desk, route=3)), row15(**dict(desk, desktop=1)), row15(**dict(desk, desktop=2, route=2)),
                       row15(**dict(working, most=8)), row15(**dict(desk, most=7)), row15(**dict(desk, most=0x3ff01)),
                       row15(**dict(linked, most=1))):
            with self.assertRaises(ValueError, msg=values):
                record({}, values, 45)
        result = {}
        record(result, row15(**dict(desk, route=2, opens=2)), 45)
        with self.assertRaises(ValueError):
            record(result, row15(**dict(desk, route=2, opens=1)), 45)
        # rc16: how often a client asked whether the service is up; the gate says when the service did not wait for the desktop.
        asked = routed+GPU["NATIVE_ASKS"]
        line16 = "M7 kmd "+" ".join(n+"=0" for n in asked)
        self.assertEqual(GPU["parse"](line16)[1]["asks"], 0)
        def row16(**changed):
            return {**dict.fromkeys(asked, 0), **changed}
        for values in (row16(), row16(asks=7), row16(**dict(desk, route=2, desktop=1, asks=31))):
            record({}, values, 46)
        with self.assertRaises(ValueError):
            record({}, row15(), 46)
        with self.assertRaises(ValueError):
            record({}, row16(), 45)
        result = {}
        record(result, row16(asks=5), 46)
        with self.assertRaises(ValueError):
            record(result, row16(asks=4), 46)
        # rc19: what the kernel refused and what the client holds; the window is 3 GiB, and 4 since 27.3-0.0.10.
        held = asked+GPU["NATIVE_HOLDS"]
        line19 = "M7 kmd "+" ".join(n+"=0" for n in held)
        self.assertEqual(GPU["parse"](line19)[1]["ask"], 0)
        def row19(**changed):
            return {**dict.fromkeys(held, 0), **changed}
        big = dict(desk, route=2, desktop=1, maps=9, pages=0x90000, most=0xbff00, live=9, own=2000, lent=1000)
        for values in (row19(), row19(**big), row19(**dict(big, refused=3, why=9, ask=300))):
            record({}, values, 49)
        refused = {}
        record(refused, row19(**dict(big, refused=3, why=9, ask=300)), 49)
        self.assertEqual(refused["native_refused"], dict(count=3, largest_mib=300, reasons=["over-the-limit-of-one-buffer", "borrowed-total-full"]))
        for bad in (dict(why=64, refused=1, ask=1), dict(refused=1), dict(why=1), dict(refused=1, why=1), dict(live=2049), dict(lent=1537),
                    dict(big, most=0xbff01)):
            with self.assertRaises(ValueError, msg=bad):
                record({}, row19(**bad), 49)
        with self.assertRaises(ValueError):
            record({}, row16(), 49)
        with self.assertRaises(ValueError):
            record({}, row19(), 48)
        with self.assertRaises(ValueError):
            record({}, row16(**dict(desk, route=2, desktop=1, maps=9, pages=9, most=0x3ff01)), 48)
        # 27.3-0.0.10: a gigabyte more.
        record({}, row19(**dict(big, most=0xfff00)), 72)
        with self.assertRaises(ValueError):
            record({}, row19(**dict(big, most=0xfff01)), 72)
        # 27.3-0.0.11: up to 3072 MiB of it lent, where the limit was 1536.
        record({}, row19(**dict(big, most=0xfff00, own=900, lent=3072)), 73)
        for rev, lent in ((73, 3073), (72, 1537)):
            with self.assertRaises(ValueError):
                record({}, row19(**dict(big, most=0xfff00, own=900, lent=lent)), rev)
        # rc20: the default opening programs the layout registers; rc19's did not.
        self.assertEqual(refused["native_layout"], "reset")
        after = dict(zip(GPU["NATIVE_AFTER"], GPU["NATIVE_LAYOUT"]))
        programmed = {}
        record(programmed, row19(**{**big, **after, **dict(stages=0x47e, writes=59)}), 50)
        self.assertEqual(programmed["native_layout"], "set")
        device = {}     # what Surface reads back (rc20): the compressor's bit 17 is not there
        record(device, row19(**{**big, **dict(after, rcmpnc=6), **dict(stages=0x47e, writes=59)}), 50)
        self.assertEqual(device["native_layout"], "set")
        unread = {}
        record(unread, row19(**{**big, **dict(after, rtplnc=0), **dict(stages=0x47e, writes=59)}), 50)
        self.assertEqual(unread["native_layout"], "reset")
        # rc22: several submissions under way, frames behind their rendering, the frequency and the temperature.
        several = {}
        record(several, row19(**dict(big, submits=20, done=12, calls=20, us=90, peak=9)), 52)
        with self.assertRaises(ValueError):
            record({}, row19(**dict(big, submits=20, done=12, calls=20, us=90, peak=9)), 51)
        with self.assertRaises(ValueError):
            record({}, row19(**dict(big, submits=21, done=12, calls=21, us=90, peak=9)), 52)
        ahead, words = GPU["async_record"], GPU["FIELDS"]["async"].split()
        def row22(**changed):
            return {**dict.fromkeys(words, 0), **changed}
        run = dict(flying=8, submitus=2000, gapus=100000, waits=9, waitus=40000, queued=10, deferred=3, swapus=5000, scanus=9000, level=6,
                   votes=2, heat=512, mostheat=640, ms3=1000, ms6=3000)
        timed = dict(several)
        ahead(timed, row22(**run), 52)
        self.assertEqual(timed["gpu_frequency"], dict(khz=915000, votes=2, failed=False, seconds={"572": 1.0, "915": 3.0}, mean_mhz=829))
        self.assertEqual(timed["gpu_celsius"], dict(last=51.2, most=64.0, invalid=0))
        self.assertEqual(timed["frame_timing_us"], dict(submit_call=100, client_gap=5000, fence_wait=2000, gpu=4, swap_call=500, scan_copy=900))
        ahead(timed, row22(**dict(run, gapus=5, votes=3, level=1, heat=300)), 52)     # a sum of microseconds went around
        for bad in (dict(votes=1), dict(mostheat=600), dict(flying=10), dict(level=0), dict(queued=2), dict(heat=700, mostheat=640), dict(event=1),
                    dict(votefails=2)):
            with self.assertRaises(ValueError, msg=bad):
                ahead(dict(timed), row22(**{**run, **bad}), 52)
        # The last record of rc22 on the Surface: WindowServer had gone, and its frames are still counted.
        gone = dict(several, native_route=dict(several["native_route"], desktop=0))
        ahead(gone, row22(**run), 52)
        with self.assertRaises(ValueError):
            ahead(dict(gone, native_route=dict(gone["native_route"], route=0)), row22(**run), 52)
        # rc23: applications beside it, no row above 572 MHz, and what is kept of a submission that did not end.
        with self.assertRaises(ValueError):
            ahead(dict(several), row22(**run), 53)
        ahead(dict(several), row22(**dict(run, level=3, flying=12, votes=2)), 53)
        extra = GPU["RC23"]
        def of(kind, **changed):
            return {**dict.fromkeys(GPU["FIELDS"][kind].split(), 0), **changed}
        word = lambda text: {"n%d" % i: int.from_bytes(text.encode().ljust(20, b"\0")[4*i:4*i+4], "little") for i in range(5)}
        shared = dict(several, native_route=dict(several["native_route"], fail=32, seq=27))
        extra["tasks"](shared, of("tasks", opens=3, now=2, peak=2, submits=7, done=6, us=900), 53)
        extra["task"](shared, of("task", place=2, pid=71, submits=5, done=4, us=800, peak=300, **word("SurfaceDrag")), 53)
        extra["lost"](shared, of("lost", who=2, taken=3, of=5, high=1, low=0x80041000, words=64, us=4000100, flying=2, level=3), 53)
        extra["pipes"](shared, of("pipes", br1h=1, br1=0x80041010, br1left=12), 53)
        self.assertEqual(shared["hang"]["of"], "SurfaceDrag")
        self.assertEqual((shared["hang"]["address"], shared["hang"]["reading"]["br1"], shared["hang"]["mhz"]), ("0x180041000", dict(address="0x180041010", left=12), 572))
        for kind, bad in (("tasks", dict(now=25, peak=25, opens=25)), ("tasks", dict(submits=6, opens=3, peak=2)), ("tasks", dict(opens=2, peak=1, submits=7)),
                          ("task", dict(place=25, submits=1)), ("task", dict(place=1, submits=1, done=2)), ("lost", dict(who=25)), ("lost", dict(taken=2, of=1)),
                          ("lost", dict(event=1))):
            with self.assertRaises(ValueError, msg=(kind, bad)):
                extra[kind](dict(shared), of(kind, **bad), 53)
        # 27.3-0.0.13: addresses nothing is mapped at, whose, and that the service goes on.
        strayed = dict(shared)
        lost = dict(count=1, who=2, low=0xbe010080, syn=0x1f0003, latewho=2, latelow=0xbe010080, latesyn=0x1f0003)
        with self.assertRaises(ValueError):
            extra["pagefault"](dict(strayed), of("pagefault", **lost), 74)
        extra["pagefault"](strayed, of("pagefault", **lost), 75)
        extra["pagefault"](strayed, of("pagefault", **dict(lost, count=9, many=3, latewho=0, latehigh=1, latelow=0x40, latesyn=0x13)), 75)
        self.assertEqual({k: v for k, v in strayed["page_faults"].items() if k != "raw"}, dict(seen=9, crowds=3,
            first=dict(of="SurfaceDrag", address="0xbe010080", what="read"), latest=dict(of="WindowServer", address="0x100000040", what="write")))
        for bad in (dict(count=0), dict(count=1), dict(count=9, many=10), dict(count=9, who=3), dict(count=9, latewho=25), dict(count=9, event=77)):
            with self.assertRaises(ValueError, msg=bad):
                extra["pagefault"](dict(strayed), of("pagefault", **dict(lost, **bad)), 75)
        # rc24: the heartbeat, a slow submission, and the loss of the service.
        live, pulse = dict(several), extra["beat"]
        with self.assertRaises(ValueError):
            pulse(live, of("beat", at=2000, submits=9, done=8, flips=7), 53)
        pulse(live, of("beat", at=2000, submits=9, done=8, flips=7, level=3), 54)
        for bad in (dict(at=1000), dict(done=11), dict(why=1, ms=400), dict(why=4), dict(fail=32), dict(why=5), dict(submits=8)):
            with self.assertRaises(ValueError, msg=bad):
                pulse(dict(live), of("beat", **{**dict(at=2600, submits=10, done=8, flips=7, ms=600), **bad}), 54)
        pulse(live, of("beat", why=1, at=2600, submits=10, done=8, flips=7, ms=600), 54)
        pulse(live, of("beat", why=4, at=6100, submits=10, done=8, flips=7, ms=4000, fail=32, of=5, taken=3), 54)
        self.assertEqual(live["heartbeats"], {"alive": 1, "slow-submission": 1, "lost": 1})
        self.assertEqual(live["incidents"][-1], dict(what="lost", at_s=6.1, ms=4000, submitted=10, done=8, code=32))
        with self.assertRaises(ValueError):
            pulse(live, of("beat", at=9000, submits=10, done=8, flips=7), 54)
        # rc25: who waited for whom, and what took long.
        now = shared["native_route"]["event"]
        timed = dict(shared, native_async=dict(event=now))
        good = dict(event=now, ordered=4, orderus=9000, ordermost=4000, held=2, heldus=3000, heldmost=2000, queueus=50, queuemost=50, rode=30)
        extra["wait"](timed, of("wait", **good), 55)
        for bad in (dict(ordermost=9001), dict(overdue=5), dict(held=0), dict(heldmost=3001), dict(rode=29), dict(event=now+1)):
            with self.assertRaises(ValueError, msg=bad):
                extra["wait"](dict(timed), of("wait", **dict(good, **bad)), 55)
        one = lambda **v: {**dict.fromkeys(GPU["FIELDS"]["stall"].split(), 0), **v}
        extra["stall"](timed, one(n=0, at=162475235, kind=1, us=50048, submits=1145), 55)
        extra["stall"](timed, one(n=3, at=162742684, kind=6, who=2, us=33631, submits=1160), 55)
        self.assertEqual(timed["stalls"], [dict(n=0, at_us=162475235, what="frame-waits-for-its-commands", ms=50.0, submits=1145),
                                           dict(n=3, at_us=162742684, what="gpu", ms=33.6, submits=1160, place=2)])
        # 27.3-0.0.10: the steps of making a buffer, with its pages for the submissions.
        steps = {}
        for kind, what in ((8, "lend-pin"), (9, "lend-wait"), (10, "buffer-map")):
            extra["stall"](steps, one(n=kind, at=7, kind=kind, us=16000, submits=5400), 72)
            self.assertEqual(steps["stalls"][-1], dict(n=kind, at_us=7, what=what, ms=16.0, pages=5400))
        for bad in (dict(us=4999), dict(who=1), dict(submits=0), dict(submits=65537), dict(kind=11)):
            with self.assertRaises(ValueError, msg=bad):
                extra["stall"]({}, one(**dict(dict(n=1, at=1, kind=8, us=9000, submits=9), **bad)), 72)
        with self.assertRaises(ValueError):
            extra["stall"]({}, one(n=1, at=1, kind=8, us=30000, submits=9), 71)
        for bad in (dict(kind=0), dict(kind=8), dict(us=19999), dict(who=1), dict(n=3), dict(kind=6, who=25)):
            with self.assertRaises(ValueError, msg=bad):
                extra["stall"](dict(timed, stalls=list(timed["stalls"])), one(**dict(dict(n=4, at=1, kind=3, us=30000), **bad)), 55)
        # rc26: the tick, the pointer on its way to the panel, and the timing as the firmware left it.
        zero = lambda kind, **v: {**dict.fromkeys(GPU["FIELDS"][kind].split(), 0), **v}
        good = zero("pace", event=now, locked=900, period=16704300, total=3904, start=40, motions=500, gap6=10, gap12=480, alone=300,
                    joined=2, aged=310, ageus=5_270_000, agemost=33000, early=20, earlyline=3000, taken=600, takenline=12)
        extra["pace"](timed, dict(good), 56)
        self.assertEqual({k: timed["pointer_pace"][k] for k in ("panel_hz", "moves_received", "age_ms", "taken_before_ms", "seen_after_ms")},
                         dict(panel_hz=59.865, moves_received=500, age_ms=17.0, taken_before_ms=3.87, seen_after_ms=0.05))
        # 27.3-0.0.2: 120 Hz, with a line noted while it was 60.
        fast = dict(good, period=8352144, total=1952, start=32, earlyline=3000)
        now120 = {k: v for k, v in timed.items() if k != "pace_raw"}
        extra["pace"](now120, dict(fast), 64)
        self.assertEqual(now120["pointer_pace"]["panel_hz"], 119.73)
        for bad, rev in ((dict(), 63), (dict(period=16704300), 64), (dict(total=3904), 64), (dict(start=40), 64)):
            with self.assertRaises(ValueError, msg=bad):
                extra["pace"]({k: v for k, v in timed.items() if k != "pace_raw"}, dict(fast, **bad), rev)
        for bad in (dict(period=9), dict(total=0), dict(start=1985), dict(slow=311), dict(agemost=5_270_001), dict(motions=481),
                    dict(earlyline=3905), dict(alone=299), dict(event=now+1)):
            with self.assertRaises(ValueError, msg=bad):
                extra["pace"](dict(timed), dict(good, **bad), 56)
        read = zero("timing", hsync=1512 << 16 | 16, vperiod=1512*3904, vstart=1512*40+40, vend=1512*1960-1, fetch=1512*3880)
        extra["timing"](timed, dict(read), 57)
        self.assertEqual({k: timed["panel_timing"][k] for k in ("lines", "first_line", "last_line", "fetch_line")},
                         dict(lines=3904, first_line=40, last_line=1960, fetch_line=3880))
        for again, rev in ((timed, 57), (dict(shared), 56)):
            with self.assertRaises(ValueError):
                extra["timing"](again, dict(read), rev)
        for kind in extra:
            with self.assertRaises(ValueError):
                extra[kind](dict(shared), of(kind, submits=7, opens=3, peak=3) if kind == "tasks" else of(kind), 52)
        unread = dict(several)
        ahead(unread, row22(flying=1, level=3, heatbad=7), 52)
        self.assertIsNone(unread["gpu_celsius"])
        with self.assertRaises(ValueError):
            ahead(dict(several), row22(**run), 51)
        with self.assertRaises(ValueError):
            ahead({}, row22(), 52)
        # The last command after 5000 votes: sequence and queue positions went around.
        prior = [dict(reason=0, raw=[0]*4) for _ in range(5)]
        off = dict(stage=20, id=33, request=0x39000321, wait_us=0, txr=744, txw=744, rxr=564, rxw=568, reason=0, raw=[0x10321, 0x39000321, 0])
        self.assertEqual(GPU["reply_detail"](off, prior, 23, 5000)["id"], 33)
        for count in (0, 4999):
            with self.assertRaises(ValueError):
                GPU["reply_detail"](off, prior, 23, count)
        # rc21: the table of operating points, the vote for its highest row, and the words of the table's message.
        votes, detail = GPU["votes_record"], GPU["reply_detail"]
        # 27.3-0.0.3: the two commands of the adaptive clock between the tables and the core, accepted or refused.
        def talk(refuse=None):
            done, tx, rx = [], 0, 0
            for i, (cmd, size, stage) in enumerate(((15, 32, 11), (3, 160, 12), (11, 4, 12), (7, 37, 12), (14, 2, 13), (10, 1, 14), (30, 4, 15), (33, 3, 20))):
                if refuse == 11 and cmd == 7:
                    continue
                request = (len(done)+1) << 20 | size << 8 | cmd
                tx += (size+3) & ~3
                done.append(detail(dict(stage=stage, id=cmd, request=request, wait_us=50, txr=tx % 1024, txw=tx % 1024, rxr=rx, rxw=rx+4,
                                        reason=7 if refuse == cmd else 0, raw=[0x10300 | cmd, request, int(refuse == cmd)]), done, 32))
                rx += 4
            return [r["id"] for r in done]
        self.assertEqual(talk(), [15, 3, 11, 7, 14, 10, 30, 33])
        self.assertEqual(talk(7), [15, 3, 11, 7, 14, 10, 30, 33])
        self.assertEqual(talk(11), [15, 3, 11, 14, 10, 30, 33])
        with self.assertRaises(ValueError):
            talk(3)
        # 27.3-0.0.4: three more rows, in a line of their own, and how much power may be used.
        upper = lambda **k: GPU["RC23"]["upper"]({}, dict(dict(g7=0x1400307, g8=0x1800308, g9=0x1a00309, d7=dep(5, 2), d8=dep(5, 2), d9=dep(5, 2)), **k), 66)
        full = GPU["parse"]("M7 async "+" ".join(f"{k}={3 if k == 'level' else 0}" for k in GPU["FIELDS"]["async"].split()+GPU["ASYNC66"]))[1]
        self.assertEqual((len(full), full["steps"]), (33, 0))
        dep = lambda mx, bx: ((0x0fffc0ff | mx << 8) & ~(63 << 20)) | bx << 20
        table = dict(phase=5, keys=0x1ff, gfx=0x380102, cx=0x400202, rows=6, khz=572000, bw=3, g2=0x400103, g3=0x800204,
                     g4=0xe00305, g5=0xe00305, g6=0x1000306, d1=dep(1, 1), d2=dep(2, 1), d3=dep(3, 1), d4=dep(4, 2), d5=dep(5, 2), d6=dep(5, 2))
        votes(table, 51)
        upper()
        upper(g9=0, d9=0)
        votes(dict(table, rows=9), 66)
        for bad in (dict(g8=0), dict(g7=0x1000306), dict(d9=0), dict(g8=0, d8=0)):
            with self.assertRaises(ValueError, msg=bad):
                upper(**bad)
        with self.assertRaises(ValueError):
            votes(dict(table, rows=9), 65)
        short = dict(table, rows=3, khz=572000, bw=3, g4=0, g5=0, g6=0, d4=0, d5=0, d6=0)
        votes(short, 51)
        votes(dict(short, rows=2, khz=410000, bw=2, g3=0, d3=0), 51)
        votes(dict(table, phase=3, rows=0, khz=0, bw=0, gfx=0, **{k: 0 for k in "g2 g3 g4 g5 g6 d1 d2 d3 d4 d5 d6".split()}), 51)
        votes(dict(phase=5, keys=0x1ff, gfx=1, cx=1), 50)
        for bad in (dict(khz=915000), dict(bw=4), dict(rows=7), dict(g3=0x400204), dict(g2=0x400100), dict(d2=0), dict(d6=dep(5, 2) | 1 << 28),
                    dict(phase=3)):
            with self.assertRaises(ValueError, msg=bad):
                votes(dict(table, **bad), 51)
        for bad in (dict(g4=0xe00305), dict(d5=dep(5, 2)), dict(khz=915000), dict(bw=4)):
            with self.assertRaises(ValueError, msg=bad):
                votes(dict(short, **bad), 51)
        with self.assertRaises(ValueError):
            votes(table, 50)
        with self.assertRaises(ValueError):
            votes(dict(phase=5, keys=0x1ff, gfx=1, cx=1), 51)
        first = dict(stage=11, id=15, request=1 << 20 | 32 << 8 | 15, wait_us=1, txr=32, txw=32, rxr=0, rxw=4, reason=0,
                     raw=[0x1030f, 1 << 20 | 32 << 8 | 15, 0])
        self.assertEqual(detail(first, [], 32)["id"], 15)
        with self.assertRaises(ValueError):
            detail(first, [], 17)
        with self.assertRaises(ValueError):
            detail(dict(first, request=1 << 20 | 17 << 8 | 15, txr=20, txw=20, raw=[0x1030f, 1 << 20 | 17 << 8 | 15, 0]), [], 32)
        result = {}
        record(result, row19(**dict(big, refused=3, why=9, ask=300)), 49)
        for less in (dict(refused=2), dict(why=1), dict(ask=200)):
            with self.assertRaises(ValueError, msg=less):
                record(dict(result), row19(**{**big, **dict(refused=3, why=9, ask=300), **less}), 49)
        early = GPU["parse"]("M7 gate initial=0 frames=0 seconds=0 updates=0 enabled=1 entry=15016 low=9672 early=1")
        self.assertEqual((early[0], early[1]["early"], early[1]["low"]), ("gate", 1, 9672))
        # rc17: what the worker waited for, and a worker that left says why.
        self.assertEqual(GPU["parse"]("M7 early lit=0 asks=1 waited=300"), ("early", dict(lit=0, asks=1, waited=300)))
        self.assertEqual(GPU["parse"]("M7 leave why=1"), ("leave", dict(why=1)))
        gate = "M7 gate initial=0 frames=0 seconds=0 updates=0 enabled=1 entry=14984 low=6328 early=1\n"
        def reader(rev, tag):
            boot = "M7 boot rev=%d session=127911e1 evidence=%x display=1 args=1 gmu=117596 sqe=119828 aqe=31940\n" % (rev, tag)
            return lambda text: GPU["decode"]((boot+gate+text).encode())
        read = reader(47, 0x272e235f)
        self.assertEqual(read("")["status"], "incomplete")
        # rc17's own journal from the Surface, to the byte.
        gone = read("M7 leave why=1\n")
        self.assertEqual((gone["status"], gone["last"], gone["reason"]), ("gpu-not-started", "leave", "suspended"))
        self.assertEqual(read("M7 early lit=1 asks=0 waited=1200\n")["early_start"], dict(lit=1, asks=0, waited=1200))
        self.assertEqual(read("M7 early lit=0 asks=3 waited=0\nM7 leave why=2\n")["reason"], "no-memory")
        for bad in ("M7 leave why=4\n", "M7 leave why=5\n", "M7 leave why=1\nM7 leave why=1\n", "M7 early lit=0 asks=0 waited=500\n",
                    "M7 early lit=2 asks=0 waited=0\n", "M7 early lit=1 asks=0 waited=250\n", "M7 early lit=1 asks=0 waited=60100\n",
                    "M7 early lit=1 asks=0 waited=0\nM7 leave why=1\n", "M7 leave why=1\nM7 early lit=1 asks=0 waited=0\n",
                    "M7 leave why=1 power=8\n", "M7 early lit=1 asks=0 waited=0 power=15\n",
                    "M7 step=1 stage=1 us=1 reg=0 value=0 idle=0 hfi=0 ack=0 error=0\n"):
            with self.assertRaises(ValueError, msg=bad):
                read(bad)
        # rc18: both lines carry the display's raw power values, and a suspended service is waited for.
        read = reader(48, 0x272f235f)
        self.assertEqual(GPU["parse"]("M7 early lit=0 asks=1 waited=300 power=45")[1]["power"], 45)
        self.assertEqual(GPU["parse"]("M7 leave why=1 power=44"), ("leave", dict(why=1, power=44)))
        went = read("M7 early lit=0 asks=1 waited=600 power=45\n")
        self.assertEqual(went["early_start"]["display"], dict(system=True, client=False, system_was_on=True, native_route=True,
                                                               hardware_stopped=False, lit=False))
        slept = read("M7 early lit=0 asks=0 waited=60000 power=44\nM7 leave why=1 power=44\n")
        self.assertEqual((slept["status"], slept["reason"], slept["display_power"]["system"], slept["display_power"]["system_was_on"]),
                         ("gpu-not-started", "suspended", False, True))
        self.assertEqual(read("M7 early lit=0 asks=0 waited=700 power=40\nM7 leave why=4 power=40\n")["reason"], "ended-while-waiting")
        for bad in ("M7 leave why=1\n", "M7 early lit=1 asks=0 waited=0\n", "M7 early lit=1 asks=0 waited=0 power=64\n", "M7 early lit=1 asks=0 waited=0 power=47\n",
                    "M7 early lit=0 asks=1 waited=0 power=15\n", "M7 leave why=1 power=64\n", "M7 leave why=4 power=40\n",
                    "M7 early lit=1 asks=0 waited=250 power=15\n"):
            with self.assertRaises(ValueError, msg=bad):
                read(bad)
        # rc29: the GPU starts alone, tells the parts of its check, and takes the display's scanout when that is lit.
        read = reader(59, 0x273a235f)
        early = "M7 early lit=0 asks=0 waited=0 power=40\n"
        order = "M7 order alone=1 slots=1 reason=0 console=1 at=5400\n"
        parts = "M7 startup steps=2300000 draw=900000 prepare=70000 fill=50000 copy=40000 read=300000 console=1200000 disk=0\n"
        failed = "M7 attach try=1 route=0 reason=27 same=0 us=60000 at=41000 unsettled=0\n"
        taken = "M7 attach try=2 route=2 reason=0 same=1 us=61000 at=42100 unsettled=0\n"
        whole = read(early+order+parts+failed+taken)
        self.assertEqual(whole["start_order"], dict(alone=True, scan_buffers_mapped=True, reason=0, console=True, uptime_ms=5400))
        self.assertEqual((whole["startup"]["draw"], [v["route"] for v in whole["attach_history"]]), (900000, [0, 2]))
        self.assertEqual(read(early+order+"M7 leave why=2 power=40\n")["reason"], "no-memory")
        # The order of rc28, by the boot argument.
        old = read("M7 early lit=1 asks=0 waited=28500 power=15\nM7 order alone=0 slots=0 reason=0 console=1 at=40800\n")
        self.assertFalse(old["start_order"]["alone"])
        for bad in (early+"M7 step=1 stage=1 us=1 reg=0 value=0 idle=0 hfi=0 ack=0 error=0\n", order, early+order+order,
                    early+order.replace("alone=1", "alone=0"), early+order.replace("reason=0", "reason=22"),
                    early+"M7 order alone=0 slots=0 reason=0 console=1 at=5400\n", early+order+parts+parts, early+order+taken,
                    early+order+failed+failed, early+order+failed+taken.replace("reason=0", "reason=5"),
                    early+order+failed+taken+taken.replace("try=2", "try=3"), early+failed):
            with self.assertRaises(ValueError, msg=bad):
                read(bad)
        with self.assertRaises(ValueError):
            reader(58, 0x2739235f)(early+order)
        # 27.3-0.0.3: the rows of the frequency table one by one, each named before it is used.
        ladder = reader(65, 0x2740235f)
        placed = order.replace("at=5400", "at=5400 began=5300 echo=0")
        def rung(why, clock, proven, trying, ceiling, at, level=3):
            return f"M7 ladder why={why} adaptive={ord(clock)} proven={proven} trying={trying} ceiling={ceiling} level={level} error=0 at={at}\n"
        notice = "M7 acd use=1 why=0 reached=4 steps=1 waited=2600 read=2 us=2100\n"
        climb = early+placed+rung(0, "?", 3, 0, 6, 8000)+notice+"M7 adaptive state=2 acks=2 levels=6\n"+rung(1, "+", 3, 4, 6, 90000)
        found = ladder(climb+rung(1, "+", 4, 5, 6, 160000, 4)+rung(3, "+", 4, 0, 4, 200000, 5))
        self.assertEqual(found["adaptive_clock"]["firmware"], "accepted")
        self.assertEqual({k: v for k, v in found["gpu_rows"].items() if k != "steps"},
                         dict(adaptive="+", proven_mhz=760, trying_mhz=None, highest_mhz=760, saved=True))
        self.assertEqual([v["why"] for v in found["gpu_rows"]["steps"]], ["start", "next-row", "next-row", "gpu-hung"])
        self.assertEqual((GPU["top_level"](found, 65), GPU["top_level"](ladder(climb), 65), GPU["top_level"]({}, 65), GPU["top_level"]({}, 64)), (5, 4, 3, 3))
        # No link to the always-on processor: as until 27.3-0.0.2.
        none = ladder(early+placed+rung(0, "?", 3, 0, 6, 8000)+rung(5, "-", 3, 0, 3, 10100)+
                    notice.replace("use=1 why=0", "use=0 why=3")+"M7 adaptive state=0 acks=0 levels=6\n")
        self.assertEqual((none["adaptive_clock"]["notice"], none["gpu_rows"]["highest_mhz"]), ("no-link", 572))
        for bad in (climb.replace("proven=3 trying=4", "proven=3 trying=5"), climb.replace("adaptive=43", "adaptive=63"), climb.replace("state=2", "state=1"),
                    climb.replace("state=2 acks=2", "state=2 acks=1"), early+placed+notice, early+placed+rung(1, "+", 3, 4, 6, 8000),
                    climb+rung(0, "+", 3, 4, 6, 91000), climb+rung(1, "+", 4, 5, 6, 80000), climb.replace("use=1 why=0", "use=1 why=3")):
            with self.assertRaises(ValueError, msg=bad):
                ladder(bad)
        with self.assertRaises(ValueError):
            reader(64, 0x273f235f)(climb)
        # 27.3-0.0.16: whether a note asked for the GPU's other route: once, behind the notice of the adaptive clock. A start that
        # takes that route goes on with lines of its own, which another tool reads.
        other = reader(78, 0x274d235f)
        asked = "M7 other wanted=0 read=2 used=0\n"
        usual = climb.replace(notice, notice+asked)
        self.assertEqual(other(usual)["other_route"], dict(wanted=None, note_error=2, used_error=0))
        self.assertEqual(other(usual.replace("wanted=0 read=2", "wanted=2 read=0"))["other_route"]["wanted"], "plain")
        self.assertNotIn("other_route", other(climb))
        for bad in (usual.replace(asked, asked+asked), early+placed+asked, usual.replace("wanted=0", "wanted=3"), usual.replace("wanted=0", "wanted=1"),
                    usual.replace("used=0", "used=5").replace("wanted=0 read=2", "wanted=1 read=0")):
            with self.assertRaises(ValueError, msg=bad):
                other(bad)
        with self.assertRaises(ValueError):
            ladder(usual)
        # 27.3-0.0.17: every start takes it, and there is no note.
        always = reader(79, 0x274e235f)
        self.assertEqual(always(climb.replace(notice, notice+"M7 other wanted=2\n"))["other_route"], dict(wanted="plain"))
        for bad in (usual, climb.replace(notice, notice+"M7 other wanted=0\n")):
            with self.assertRaises(ValueError, msg=bad):
                always(bad)
        with self.assertRaisesRegex(ValueError, "turnip_report"):
            other(early+placed+rung(0, "?", 3, 0, 6, 8000)+notice+asked.replace("wanted=0 read=2", "wanted=1 read=0")+"M7 turnip step=1 value=0 at=9000\n")
        # rc30: when the service started, and whether the lines went to the screen.
        new, line = reader(60, 0x273b235f), order.replace("\n", " began=5120 echo=0\n")
        start = new(early+line+parts)["start_order"]
        self.assertEqual((start["service_ms"], start["uptime_ms"], start["echoed"]), (5120, 5400, False))
        for bad in (order, line.replace("echo=0", "echo=2"), line.replace("began=5120", "began=5401")):
            with self.assertRaises(ValueError, msg=bad):
                new(early+bad)
        with self.assertRaises(ValueError):
            read(early+line)
        # rc32: the display's own counts.
        screen = GPU["RC23"]["screen"]
        counts = lambda **k: GPU["parse"]("M7 screen " + " ".join("%s=%u" % (n, {**dict(event=3, frames=90, mean=600, peak=9000, slow=0,
                          ticks=4000, layers=5, compressed=90, empty=2, reused=70, lit=1, unlit=0), **k}[n])
                          for n in GPU["FIELDS"]["screen"].split()))[1]
        seen = {}
        screen(seen, counts(event=0, frames=0, mean=0, peak=0, layers=0, compressed=0, empty=0, reused=0, ticks=900, lit=0), 62)
        screen(seen, counts(), 62)
        screen(seen, counts(frames=95, mean=580), 62)
        self.assertEqual((seen["screen"]["frames"], seen["screen"]["layers"]), (95, 5))
        for less in (dict(frames=94), dict(frames=95, peak=8999), dict(frames=95, lit=3), dict(frames=95, layers=1 << 16), dict(frames=95, slow=200)):
            with self.assertRaises(ValueError, msg=less):
                screen(dict(seen), counts(**less), 62)
        with self.assertRaises(ValueError):
            screen({}, counts(), 61)
        # The two pictures are in the GPU's tables from the start; what the checks of the display found comes with the route.
        pages, changed = GPU["scan_pages"], GPU["display_changed"]
        self.assertEqual((pages({}, 0), pages({}, 2), pages(whole, 0), pages(whole, 2), pages(old, 0), pages(old, 2)),
                         (0, 10800, 10800, 10800, 0, 10800))
        none = dict(event=0, revision=0, proof=31, room=2, sids=0, walk=0, layout=0, fmt=0, route=0, reason=0, moves=0, flips=0)
        lit = dict(none, event=3, revision=0xc0020000, sids=17, layout=0x30000, fmt=1, route=2, moves=4, flips=9)
        self.assertFalse(changed(whole, [none, dict(none, event=1), lit, dict(lit, flips=10)], 2))
        self.assertFalse(changed(whole, [none, lit, dict(lit, flips=10)], 2))
        for rows, at in (([none, lit, dict(lit, sids=153)], 2), ([none, lit, dict(lit, flips=8)], 2), ([none, lit, none], 2)):
            self.assertTrue(changed(whole, rows, at))
        self.assertTrue(changed(read(early+order), [none, lit], 1))     # no record of the taking
        self.assertTrue(changed(old, [none, lit], 1))
        self.assertFalse(changed(old, [lit, dict(lit, moves=5)], 1))
        # A stage that is done stays done.
        result = {}
        record(result, row(**groups), 37)
        with self.assertRaises(ValueError):
            record(result, row(**dict(groups, stages=0x27e, writes=57)), 37)

    def test_kernel_stack_records(self):
        gate = "M7 gate initial=2 frames=14 seconds=17 updates=2 enabled=1"
        svc = ("M7 service event=1 ticks=9 end=0 checked=0 firstus=0 inactive=0 shape=0 backing=0 store=0 multi=0 "
               "resource=0 busy=0 encoded=0 retries=0 completed=0 quiet=3")
        self.assertNotIn("low", GPU["parse"](gate)[1])
        self.assertEqual(GPU["parse"](gate+" entry=15184 low=9544")[1]["low"], 9544)
        self.assertEqual(GPU["parse"](svc+" stack=7000 caller=6000")[1]["caller"], 6000)
        for bad in (gate+" entry=15184", gate+" low=9544 entry=15184", svc+" stack=7000", svc+" stack=1b58 caller=6000"):
            with self.assertRaises(ValueError):
                GPU["parse"](bad)
        record = GPU["stack_record"]
        old, new = GPU["parse"](gate)[1], GPU["parse"](gate+" entry=15184 low=9544")[1]
        for values, rev in ((old, 33), (new, 32)):
            with self.assertRaises(ValueError):
                record({}, "gate", values, rev)
        result = {}
        record(result, "gate", old, 32)
        self.assertEqual(result, {})
        record(result, "gate", new, 33)
        self.assertEqual(result["kernel_stack"], dict(size=16384, entry=15184, first_write=9544, worker_least=9544, caller_least=0))
        row = lambda stack, caller: dict(stack=stack, caller=caller)
        record(result, "service", row(9544, 0), 33)
        record(result, "service", row(8000, 7200), 33)
        record(result, "service", row(8000, 6100), 33)
        self.assertEqual((result["kernel_stack"]["worker_least"], result["kernel_stack"]["caller_least"]), (8000, 6100))
        for stack, caller in ((8001, 6100), (0, 6100), (8000, 6101), (8000, 0), (100, 6100), (8000, 16384), (8000, 100)):
            with self.assertRaises(ValueError):
                record(dict(kernel_stack=dict(result["kernel_stack"])), "service", row(stack, caller), 33)
        for entry, low in ((0, 9544), (15184, 0), (2047, 1000), (16384, 9544), (15184, 15185), (15184, 127)):
            with self.assertRaises(ValueError):
                record({}, "gate", dict(entry=entry, low=low), 33)
        # Not armed: both fields stay 0 for the whole journal.
        idle = {}
        record(idle, "gate", dict(entry=0, low=0), 33)
        record(idle, "service", row(0, 0), 33)
        record(idle, "service", row(0, 5000), 33)
        with self.assertRaises(ValueError):
            record(idle, "service", row(9000, 5000), 33)
        with self.assertRaises(ValueError):
            record({}, "service", row(0, 0), 33)
        with self.assertRaises(ValueError):
            record({}, "service", {}, 33)

    def test_r30_audit(self):
        self.assertEqual(GPU["BOOT_TAGS"][30],0x271d235b)
        self.assertEqual(GPU["BOOT_TAGS"][31],0x271e235b)
        self.assertEqual(GPU["BOOT_TAGS"][32],0x271f235b)
        self.assertEqual(GPU["BOOT_TAGS"][33],0x2720235b)
        self.assertEqual(GPU["BOOT_TAGS"][34],0x2721235b)
        self.assertEqual(GPU["BOOT_TAGS"][35],0x2722235b)
        self.assertEqual(GPU["BOOT_TAGS"][36],0x2723235b)
        self.assertEqual(GPU["BOOT_TAGS"][37],0x2724235b)
        self.assertEqual(GPU["BOOT_TAGS"][38],0x2725235b)
        self.assertEqual(GPU["BOOT_TAGS"][39],0x2726235b)
        self.assertEqual(GPU["BOOT_TAGS"][40],0x2727235b)
        self.assertEqual(GPU["BOOT_TAGS"][41],0x2728235b)
        self.assertEqual(GPU["BOOT_TAGS"][42],0x2729235b)
        self.assertEqual(GPU["BOOT_TAGS"][43],0x272a235b)
        self.assertEqual(GPU["BOOT_TAGS"][44],0x272b235b)
        self.assertEqual(GPU["BOOT_TAGS"][45],0x272c235b)
        self.assertEqual(GPU["BOOT_TAGS"][46],0x272d235b)
        self.assertEqual(GPU["BOOT_TAGS"][47],0x272e235b)
        self.assertEqual(GPU["BOOT_TAGS"][48],0x272f235b)
        self.assertEqual(GPU["BOOT_TAGS"][49],0x2730235b)
        self.assertEqual(GPU["BOOT_TAGS"][50],0x2731235b)
        self.assertEqual(GPU["BOOT_TAGS"][51],0x2732235b)
        self.assertEqual(GPU["BOOT_TAGS"][52],0x2733235b)
        self.assertEqual(GPU["BOOT_TAGS"][53],0x2734235b)
        self.assertEqual(GPU["BOOT_TAGS"][54],0x2735235b)
        self.assertEqual(GPU["BOOT_TAGS"][55],0x2736235b)
        self.assertEqual(GPU["BOOT_TAGS"][56],0x2737235b)
        self.assertEqual(GPU["BOOT_TAGS"][57],0x2738235b)
        self.assertEqual(GPU["BOOT_TAGS"][58],0x2739235b)
        self.assertEqual(GPU["BOOT_TAGS"][59],0x273a235b)
        self.assertEqual(GPU["BOOT_TAGS"][60],0x273b235b)
        self.assertEqual(GPU["BOOT_TAGS"][61],0x273c235b)
        self.assertEqual(GPU["BOOT_TAGS"][62],0x273d235b)
        # Of each version since: what the kernel, the loader and the decoder call it has to agree.
        now=runpy.run_path(str(Path(__file__).resolve().parents[2]/"platform/version.py"))
        self.assertEqual((max(GPU["RELEASE"]),GPU["RELEASE"][now["REVISION"]]),(now["REVISION"],now["VERSION"]))
        self.assertEqual(GPU["BOOT_TAGS"][now["REVISION"]],((0x2700+now["REVISION"]-1)<<16)|0x235b)
        self.assertEqual(GPU["RELEASE"],{31:"rc1",32:"rc2",33:"rc3",34:"rc4",35:"rc5",36:"rc6",37:"rc7",38:"rc8",39:"rc9",40:"rc10",41:"rc11",42:"rc12",43:"rc13",44:"rc14",45:"rc15",46:"rc16",47:"rc17",48:"rc18",49:"rc19",50:"rc20",51:"rc21",52:"rc22",53:"rc23",54:"rc24",55:"rc25",56:"rc26",57:"rc27",58:"rc28",59:"rc29",60:"rc30",61:"rc31",62:"rc32",63:"27.3-0.0.1",64:"27.3-0.0.2",65:"27.3-0.0.3",66:"27.3-0.0.4",67:"27.3-0.0.5",68:"27.3-0.0.6",69:"27.3-0.0.7",70:"27.3-0.0.8",71:"27.3-0.0.9",72:"27.3-0.0.10",73:"27.3-0.0.11",74:"27.3-0.0.12",75:"27.3-0.0.13",76:"27.3-0.0.14",77:"27.3-0.0.15",78:"27.3-0.0.16",79:"27.3-0.0.17",80:"27.3-0.0.18",81:"27.3-0.0.19",82:"27.3-0.0.20",83:"27.3-0.0.21",84:"27.3-0.0.22",85:"27.3-0.0.23"})
        # 48 pages of the generic shader package, then 48 of the lanes.
        self.assertEqual([GPU["mapped_pages"](r) for r in (12,18,20,23,30,31,32)],
                         [11910,11934,11951,11967,11967,12015,12063])
        fields=GPU["FIELDS"]["auditws"].split()
        values={key:(1 if key=="available" else i+10) for i,key in enumerate(fields)}
        line="M7 auditws "+" ".join(f"{key}={v}" for key,v in values.items())
        self.assertEqual(GPU["parse"](line),("auditws",values))
        for bad in (line+" extra=1",line.replace("render=12","render=4294967296"),
                    line.replace("available=1","available=2"),line.replace("offered=","completed=")):
            with self.assertRaises(ValueError):
                GPU["parse"](bad)

    def test_r29_residency_and_render(self):
        self.assertEqual(GPU["BOOT_TAGS"][29],0x271c235b)
        row=dict(cold0=50000,hot0=4000,after0=5000,cold1=51000,hot1=4500,after1=5100,
                 method=2,resident=3,tests=2,control=0,stale=0,other=0,proven=1)
        GPU["validate_residency"](row)
        for name,n in dict(proven=0,hot0=30000,cold1=1,after0=29000,stale=1,other=1,control=1,
                           method=3,resident=1,tests=0).items():
            with self.assertRaises(ValueError):
                GPU["validate_residency"](dict(row,**{name:n}))
        for kind in ("passws","passapp"):
            fields=GPU["FIELDS"][kind].split()
            self.assertEqual(len(fields),33)
            line="M7 "+kind+" "+" ".join(f"{k}={i}" for i,k in enumerate(fields))
            self.assertEqual(GPU["parse"](line)[1]["replay"],32)

    def test_r28_coherence_and_dependencies(self):
        signature=GPU["decode_masks"]({"barrier":(1<<17)|(1<<25)|(1<<26)|(1<<23)|4})
        self.assertEqual(signature["rejected_signatures"],
                         ["color_1","color_7","depth_output","live_disabled_input"])
        self.assertEqual(signature["barriers"],["render"])
        self.assertNotIn("rejected_signatures",GPU["decode_masks"]({"barrier":65536}))
        for kind in ("whyws","whyapp","cache"):
            fields=GPU["FIELDS"][kind].split()
            line="M7 "+kind+" "+" ".join(f"{k}={i+10}" for i,k in enumerate(fields))
            name,row=GPU["parse"](line)
            self.assertEqual((name,row[fields[-1]]),(kind,len(fields)+9))
            with self.assertRaises(ValueError):
                GPU["parse"](line.rsplit(" ",1)[0])
        self.assertEqual(GPU["BOOT_TAGS"][28],0x271b235b)

    def test_r27_stages_and_mapping(self):
        for kind in ("execws","execapp","pin"):
            fields=GPU["FIELDS"][kind].split()
            line="M7 "+kind+" "+" ".join(f"{k}={i+10}" for i,k in enumerate(fields))
            name,row=GPU["parse"](line)
            self.assertEqual((name,row[fields[-1]]),(kind,len(fields)+9))
            with self.assertRaises(ValueError):
                GPU["parse"](line.rsplit(" ",1)[0])
        self.assertEqual(GPU["BOOT_TAGS"][27],0x271a235b)

    def test_r26_destination_and_control(self):
        for kind in ("outws", "outapp"):
            fields=GPU["FIELDS"][kind].split()
            line="M7 "+kind+" "+" ".join(f"{k}={i+1}" for i,k in enumerate(fields))
            name,row=GPU["parse"](line)
            self.assertEqual((name,row["queued"],row["retired"],row["arith"]),(kind,9,10,33))
            with self.assertRaises(ValueError):
                GPU["parse"](line.rsplit(" ",1)[0])
        self.assertEqual(GPU["BOOT_TAGS"][26],0x2719235b)
        reasons=GPU["decode_masks"]({"barrier": (1<<8)|(1<<13)|(1<<16)|2})
        self.assertEqual(reasons["barriers"],["compute"])
        self.assertEqual(reasons["rejected_target_traits"],["absent","buffer_or_inplace","swizzle"])

    def test_r25_texture_and_scheduling(self):
        for kind in ("pathws", "pathapp"):
            fields=GPU["FIELDS"][kind].split()
            line="M7 "+kind+" "+" ".join(f"{k}={i+1}" for i,k in enumerate(fields))
            name,row=GPU["parse"](line)
            self.assertEqual((name,row["stageok"],row["mixedok"],row["appblits"]),(kind,9,27,33))
            with self.assertRaises(ValueError):
                GPU["parse"](line.rsplit(" ",1)[0])
        self.assertEqual(GPU["BOOT_TAGS"][25],0x2718235b)

    def test_r24_specialization_buffer_and_order_diagnostics(self):
        for kind in ("detailws", "detailapp"):
            fields=GPU["FIELDS"][kind].split()
            line="M7 "+kind+" "+" ".join(f"{k}={i+1}" for i,k in enumerate(fields))
            name,row=GPU["parse"](line)
            self.assertEqual((name,row["typed"],row["fetch"],row["vertexid"]),(kind,2,19,33))
            with self.assertRaises(ValueError):
                GPU["parse"](line.rsplit(" ",1)[0])
        self.assertEqual(GPU["BOOT_TAGS"][24],0x2717235b)

    def test_r24_rejection_masks(self):
        for kind in ("masksws","masksapp"):
            fields=GPU["FIELDS"][kind].split()
            data=dict(rt3=1<<31, rt7=5, fc1=1<<14, vslot=8, fslot=2, barrier=9, rejects=1<<6)
            line="M7 "+kind+" "+" ".join(f"{k}={data.get(k,0)}" for k in fields)
            name,row=GPU["parse"](line)
            self.assertEqual(name,kind)
            self.assertEqual(GPU["decode_masks"](row),dict(target_formats=[127,224,226],
                constant_indices=[46],vertex_slots=[3],fragment_slots=[1],
                barriers=["blit","event"],unsupported_operations=[6]))

    def test_r23_library_and_fp16_diagnostics(self):
        for kind in ("routews", "routeapp"):
            fields=GPU["FIELDS"][kind].split()
            line="M7 "+kind+" "+" ".join(f"{k}={i+1}" for i,k in enumerate(fields))
            name,row=GPU["parse"](line)
            self.assertEqual((name,row["fat"],row["vs"],row["halfok"]),(kind,3,14,33))
            with self.assertRaises(ValueError):
                GPU["parse"](line.rsplit(" ",1)[0])
        self.assertEqual(GPU["BOOT_TAGS"][23],0x2716235b)

    def test_r22_pipeline_diagnostics(self):
        for kind in ("pipews","pipeapp"):
            fields=GPU["FIELDS"][kind].split()
            line="M7 "+kind+" "+" ".join(f"{k}={i+1}" for i,k in enumerate(fields))
            name,row=GPU["parse"](line)
            self.assertEqual((name,row["dsdecl"],row["partial"]),(kind,3,17))
            with self.assertRaises(ValueError):
                GPU["parse"](line.rsplit(" ",1)[0])
        self.assertEqual(GPU["BOOT_TAGS"][22],0x2715235b)
        self.assertEqual(GPU["BOOT_TAGS"][21],0x2714235b)

    def test_r21_air_and_release(self):
        for kind in ("airws","airapp"):
            fields=GPU["FIELDS"][kind].split()
            line="M7 "+kind+" "+" ".join(f"{k}={i+1}" for i,k in enumerate(fields))
            name,row=GPU["parse"](line)
            self.assertEqual((name,row["special"],row["retry"]),(kind,19,25))
            with self.assertRaises(ValueError):
                GPU["parse"](line.rsplit(" ",1)[0])
        names=GPU["FIELDS"]["drain"].split()+GPU["BUS20"]+GPU["BUS21"]
        history=[]
        for event in range(1,6):
            row=dict.fromkeys(names,0)
            row.update(event=event,path=3,us=event,sqe0=1,sqe1=1,
                       stable=2 if event>=3 else 0,reset=int(event>=4))
            if event>=2:
                row.update(client=3,arbiter=3,gx_off=3,rpmh=15,
                           beforedrop=1,gxack=1,latch=3,initialack=3,prime=1,redrive=1)
            if event==5:
                row.update(routes=7,sync=3,banks=3)
            history.append(row)
        verify=GPU["verify_drain"]
        verify(history,[dict(busy=1)],path=3)
        for key,bad in [("gxinit",1),("gxack",0),("gxack",0xffffffff),("gxreq",1),
                        ("gxclear",1),("gxclear",0xffffffff),("latch",1),("clear",3)]:
            corrupt=[dict(row) for row in history]
            corrupt[1][key]=bad
            with self.assertRaises(ValueError):
                verify(corrupt,[dict(busy=1)],path=3)
        self.assertEqual(GPU["DRAIN_ERRORS"][-2:],["gx-halt","gx-release"])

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

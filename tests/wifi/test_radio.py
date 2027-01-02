# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
import os
from pathlib import Path
import plistlib
import re
import sys
import subprocess
import tempfile
import unittest
from unittest.mock import patch

sys.path[:0] = [str(Path(__file__).resolve().parents[2] / folder) for folder in ("diagnostics", "installer")]
import report
import services as svc


class Radio(unittest.TestCase):
    def test_one_wifi_port(self):
        """27.3-1.1.3: networksetup listed awdl0 as a second Wi-Fi. Hidden is the interface of awdl0 alone, and before anybody is told of it."""
        source = (Path(__file__).resolve().parents[2] / "drivers/wifi/X1EEthernet.cpp").read_text()
        code = re.sub(r"//[^\n]*", "", source)
        start = code[code.index("bool X1EEthernet::start("):code.index("void X1EEthernet::stop(")]
        awdl = re.search(r"if \(fIsAwdl\) \{([^{}]*IO80211P2PInterface[^{}]*)\} else \{([^{}]*)\}", start)
        self.assertEqual(re.findall(r"(\S*)setProperty\(\"Hidden(\w+)\", (\w+)\)", code), [("fInterface->", "Interface", "true")])
        self.assertIn('fInterface->setProperty("HiddenInterface", true);', awdl[1])
        self.assertNotIn("Hidden", awdl[2])
        self.assertLess(start.index("attachInterface("), start.index("HiddenInterface"))
        self.assertLess(start.index("HiddenInterface"), start.index("fInterface->registerService("))

    def test_line(self):
        with tempfile.TemporaryDirectory() as scratch:
            test = Path(scratch) / "line"
            subprocess.run(["clang++", "-std=c++17", "-O1", "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
                            Path(__file__).with_name("line.cpp"), "-o", test], check=True)
            print(subprocess.run([test], check=True, timeout=15, capture_output=True, text=True).stdout, end="")

    def test_trace(self):
        with tempfile.TemporaryDirectory() as scratch:
            test=Path(scratch)/"wifi-trace"
            subprocess.run(["clang++","-std=c++17","-O1","-Wall","-Wextra","-Werror",
                            "-fsanitize=address,undefined","-fno-sanitize-recover=all",
                            Path(__file__).with_name("wifi_trace.cpp"),"-o",test],check=True)
            subprocess.run([test],check=True,timeout=15)

    def test_trace_reports(self):
        lines = [
            "milestones sampled=255 firstat=7 urat=7 added=11 predb=0 reply=11 msiseen=0 msitest=15 aspm=7",
            "aer available=5 rootat=7 cardat=0 rootunc=1048576 cardunc=0 rootcor=0 cardcor=0 roothead=9 cardhead=0",
            "traffic rootvalid=7 cardvalid=0 rootreads=1 cardreads=0 rootdata=0 carddata=0 rootempty=1 cardempty=0",
            "eventq quality=3 exponent=8 changed=1 matched=1 foundat=8 evtype=17 detailbits=3 area=1",
            "boarddata subsystem=0 chipid=2 boardid=255 events=237 picked=4 failure=0 result=0"]
        pts,aer,tlp,q,board=[report.decode("Surface M61 "+s)[1] for s in lines]
        self.assertEqual(pts["first_ur"],"submitted")
        self.assertEqual(aer["root_request"],dict(step="submitted",wlan=True,write=False,area="first-page"))
        self.assertIsNone(tlp["carddata"])
        self.assertEqual(tlp["rootdata"],0)
        self.assertEqual(q["region"],"first-page")
        self.assertEqual(board["selection"],"reference-3378")
        for i,(k,v) in enumerate((("urat=7","urat=10"),("roothead=9","roothead=8"),
                                  ("cardreads=0","cardreads=1"),("quality=3","quality=2"),
                                  ("events=237","events=1"))):
            self.assertIsNone(report.decode("Surface M61 "+lines[i].replace(k,v)))

    def test_discovery_h4(self):
        with tempfile.TemporaryDirectory() as scratch:
            here = Path(__file__).resolve().parent
            obj, test = Path(scratch)/"h4.o", Path(scratch)/"discovery"
            flags = ["-O1", "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined",
                     "-fno-sanitize-recover=all"]
            subprocess.run(["clang", "-std=c11", "-DSURFACE_2076=1", *flags, "-c",
                            here.parents[1]/"drivers/bluetooth/X1EBtH4.c", "-o", obj], check=True)
            subprocess.run(["clang++", "-std=c++17", *flags, here.parent/"bluetooth/discovery.cpp", obj,
                            "-o", test], check=True)
            subprocess.run([test], check=True, timeout=15)

    def test_picker_events(self):
        def event(boot, tag, result, count):
            return {"bootUUID":boot, "subsystem":"org.surfacedarwin.bluetooth",
                    "eventMessage":f"Surface M65 finder event={tag} result={result} count={count}"}
        events=[event("A", 6, 1, 2), event("A", 11, 0, 1), event("A", 10, -1, 0),
                event("B", 10, 0, 1), event("B", 6, 0, 3), event("B", 10, 0, 5)]
        events.append({**events[3], "bootUUID":"A", "subsystem":"other"})
        events.append({**events[3], "bootUUID":"A", "eventMessage":events[3]["eventMessage"]+" private"})
        a,b=report.picker_summary(events)
        self.assertFalse(a["classic_paired"])
        self.assertTrue(a["le_link_seen"])
        self.assertEqual(a["connectable_reports"],1)
        self.assertTrue(b["classic_paired"])
        self.assertFalse(b["le_link_seen"])
        self.assertEqual(b["events"]["pair-result"]["times"],1)
        self.assertEqual(b["connectable_reports"],0)

    def test_mhi_startup(self):
        fail=("startup seen=4351 failed=8 rc=fffffffb ee=0 dev=0 powerstate=1 elapsed=215 "
              "refused=0 repaired=0")
        early=("download polls=3 resets=0 initial=0 final=0 firstkib=512 chunks=0 "
               "bhi=3 bhie=0 booterr=47")
        w="wlan window=3f0c801 aperture=1 stage=15 fault=ffffff92 files=7 gate=2 sidbits=20 mmu=2d mhi=0"
        smmu=("smmu step=10 fmt=1 width=19 split=8 span=9 qlog=8 prior=13 flags=f syncs=5 "
              "undo=1 blocks=63 cause=0 fresh=0 live=0 model=0")
        def collect(*extras):
            lines=["loaded","revision build=12","tablet board=100ff pci=46b3804 fabric=ff",
                   "preflight syncs=3 blocks=63 moved=1 cerror=0 gerror=0",*extras]
            result,=report.summaries({"bootUUID":"A","eventMessage":"Surface M61 "+s} for s in lines)
            return result
        binding="binding gate=4 state=14 guards=127 passes=2 streams=256 reason=0 phase=0 role=0 refusal=0 dirty=0 tagged=1"
        r=collect(fail,early,w,smmu,binding)
        self.assertEqual(r["startup"]["first_error"],"bhi-reply")
        self.assertEqual(r["startup"]["errno"],-5)
        self.assertTrue(r["checks"]["wifi_mapping_restored"])
        self.assertFalse(r["checks"]["wifi_bhi_complete"] or r["checks"]["wifi_mission"])
        complete="startup seen=8191 failed=0 rc=0 ee=2 dev=2 powerstate=4 elapsed=403 refused=0 repaired=1"
        both=early.replace("chunks=0 bhi=3 bhie=0 booterr=47","chunks=12 bhi=2 bhie=2 booterr=0")
        r=collect(complete,both,w.replace("stage=15 fault=ffffff92","stage=16 fault=0"))
        for flag in ("wifi_bhi_complete","wifi_bhie_complete","wifi_mission"):
            self.assertTrue(r["checks"][flag])
        self.assertFalse(r["checks"]["wifi_scan"])
        for bad in (fail.replace("seen=4351","seen=8"),fail.replace("failed=8","failed=0"),
                    early.replace("resets=0","resets=4"),both.replace("chunks=12","chunks=13"),
                    "preflight syncs=0 blocks=63 moved=1 cerror=0 gerror=0"):
            self.assertIsNone(report.decode("Surface M61 "+bad))

    def test_delivery(self):
        text=("delivery mode=2 contexts=7 reread=1 txmatch=7 debugmatch=3 detail=6536 "
              "priorpci=0 newpci=0 evtalias=0")
        startup=("startup seen=4351 failed=8 rc=fffffffb ee=0 dev=0 powerstate=2 elapsed=208 "
                 "refused=0 repaired=0")
        wlan="wlan window=3f0c801 aperture=1 stage=15 fault=ffffff92 files=7 gate=2 sidbits=20 mmu=2d mhi=0"
        lines=["loaded","revision build=13","tablet board=100ff pci=46b3804 fabric=ff",wlan,
               startup,text,"download polls=2 resets=0 initial=0 final=0 firstkib=512 chunks=0 "
               "bhi=3 bhie=0 booterr=4010967296"]
        r,=report.summaries({"bootUUID":"A","eventMessage":"Surface M61 "+v} for v in lines)
        self.assertEqual(r["delivery"]["addressing"],"private-identity")
        self.assertEqual(r["delivery"]["event_alias"],"unknown")
        self.assertTrue(r["checks"]["wifi_contexts_synced"])
        self.assertTrue(r["checks"]["wifi_first_readback"] and r["checks"]["wifi_first_programmed"])
        self.assertFalse(r["checks"]["wifi_bhi_complete"] or r["checks"]["wifi_image_readback"])
        for k,v in (("contexts=7","contexts=8"),("reread=1","reread=4"),("txmatch=7","txmatch=6"),
                    ("detail=6536","detail=4294967295"),("evtalias=0","evtalias=3")):
            self.assertIsNone(report.decode("Surface M61 "+text.replace(k,v)))
        for i,name in enumerate(("mapping","data-visibility","bhi-registers"),9):
            _,state=report.decode("Surface M61 "+startup.replace("refused=0","refused="+str(i)))
            self.assertEqual(state["guard"],name)

    def test_stage2_evidence(self):
        stage="stage2 method=1 error=0 direct=0 tg=0 sl=1 t0=32 ps=2 caps=3 oas=40 first=1"
        walk=("walk level=2 s2ap=3 af=1 attr=15 passes=3 okmib=126 tables=8 tried=0 hits=0 "
              "bestpages=32256 holes=0 denials=0")
        smmu=("smmu step=10 fmt=1 width=19 split=8 span=9 qlog=8 prior=13 flags=f syncs=0 "
              "undo=0 blocks=63 cause=0 fresh=0 live=1 model=0")
        common=["loaded","revision build=8","tablet board=100ff pci=46b3804 fabric=ff",
                "reserve state=7 attempts=1 order=3 error=0 stride=48 descriptors=319 runs=273 "
                "attrs=39 candidates=127 protected=31 checked=127 nonwb=0 dropped=0",
                "ranges sealed=1 early=438 final=310 divided=926 probes=154675 nc=2737 readonly=0 blocked=165",
                "domain handoff=2 rejected=0 leaves=0 contexts=0 reassigned=0 verified=1",
                "wlan window=3f0c801 aperture=1 stage=12 fault=0 files=7 gate=2 sidbits=20 mmu=2d mhi=0"]
        def summary(*lines):
            rows=({"bootUUID":"A","eventMessage":"Surface M61 "+v} for v in [*common,*lines])
            r,=report.summaries(rows)
            return r
        r=summary(stage,walk,smmu)
        self.assertTrue(r["checks"]["wifi_stage2_reused"] and r["checks"]["wifi_translated"])
        self.assertFalse(r["checks"]["wifi_started"] or r["checks"]["wifi_scan"])
        self.assertEqual(r["wlan"]["dma_gate"],"existing-stage-2-identity")
        binding="binding gate=4 state=13 guards=127 passes=2 streams=4 reason=0 phase=3 role=0 refusal=0 dirty=1 tagged=1"
        handover="handover policy=1 attempts=2 mask=f usec=30"
        missing=stage.replace("method=1 error=0 direct=0","method=0 error=7 direct=7")
        private=smmu.replace("syncs=0","syncs=3")
        for proof,edge,ok in [(binding,handover,True),(binding.replace("passes=2","passes=1"),handover,False),
                              (binding,handover.replace("mask=f","mask=7"),False),
                              (binding,handover.replace("policy=1","policy=2"),False)]:
            res=summary("revision build=10",edge,proof,missing,private,
                        "cmdq sampled=1 producer=7 consumer=7 cerror=0 gerror=0")
            self.assertEqual(res["checks"]["wifi_private_stage2"],ok)
            self.assertEqual(res["checks"]["wifi_translated"],ok)
            self.assertFalse(res["checks"]["wifi_stage2_reused"])
        aliases=("aliases detail=0 l1=2048 l2=256 span=0 offset=0 rounded=1 shared=1 unique=1 "
                 "duplicates=1 peer=2 first=2 low=4096 width=9 cloned=1 moved=1")
        for audit,ok in [([aliases],True),([],False),([aliases.replace("moved=1","moved=0")],False),
                         ([aliases.replace("detail=0","detail=5")],False)]:
            res=summary("revision build=11",handover,binding,missing,private,
                        "cmdq sampled=1 producer=7 consumer=7 cerror=0 gerror=0",*audit)
            self.assertEqual(res["checks"]["wifi_private_leaf"],ok)
            self.assertEqual(res["checks"]["wifi_translated"],ok)
            self.assertFalse(res["checks"]["wifi_started"] or res["checks"]["wifi_scan"])
        self.assertIsNone(report.decode("Surface M61 "+aliases.replace("low=4096","low=16384")))
        self.assertIsNone(report.decode("Surface M61 "+aliases.replace("cloned=1","cloned=0")))
        moved=stage.replace("method=1","method=2").replace("direct=0","direct=9")
        with tempfile.TemporaryDirectory() as d:
            root=Path(d)
            logs=root/"private/var/log"
            logs.mkdir(parents=True)
            lines=common+[moved,walk.replace("tried=0 hits=0","tried=769 hits=1"),smmu]*170
            (logs/"surface-m61-09.log").write_text("".join("Surface M61 "+v+"\n" for v in lines))
            r,=report.summaries(report.journals(root))
            self.assertEqual(r["wlan"]["dma_gate"],"existing-stage-2-translated")
            self.assertEqual(r["stage2"]["identity_result"],"unmapped")
        for extra in ([],[walk.replace("okmib=126","okmib=62")],[walk.replace("s2ap=3","s2ap=1")]):
            self.assertFalse(summary(stage,*extra,smmu)["checks"]["wifi_translated"])
        for bad in (stage.replace("method=1","method=3"),stage.replace("error=0","error=19"),
                    smmu.replace("syncs=0","syncs=2"),walk.replace("passes=3","passes=0"),
                    walk.replace("hits=0","hits=1"),walk.replace("okmib=126","okmib=128")):
            self.assertIsNone(report.decode("Surface M61 "+bad))
        failed=stage.replace("method=1","method=0").replace("error=0","error=10")
        self.assertEqual(report.decode("Surface M61 "+failed)[1]["reason"],"read-write-permissions")

    def test_r7_journal(self):
        ranges="ranges sealed=1 early=146 final=302 divided=36 probes=44 nc=12 readonly=8 blocked=652"
        access=("access role=1 write=0 kind=4 rights=16 pieces=2 rootcheck=11 queuecheck=12 "
                "rootkind=4 rootrights=16 queuekind=2 queuerights=2")
        domain="domain handoff=2 rejected=11 leaves=0 contexts=0 reassigned=0 verified=0"
        with tempfile.TemporaryDirectory() as d:
            root=Path(d)
            logs=root/"private/var/log"
            logs.mkdir(parents=True)
            lines=["loaded","revision build=7","tablet board=100ff pci=46b3804 fabric=ff",
                   ranges,domain,*([access]*900)]
            (logs/"surface-m61-08.log").write_text("".join("Surface M61 "+v+"\n" for v in lines))
            r,=report.summaries(report.journals(root))
            self.assertTrue(r["checks"]["wifi_final_map"])
            self.assertEqual(r["domain"]["reason"],"permission-unknown")
            self.assertEqual(r["access"]["operation"],"stream-table")
            self.assertEqual(r["access"]["queue_reason"],"write-to-read-only")
            self.assertEqual(r["ranges"]["nc"],12)
        for bad in (ranges.replace("final=302","final=0"),ranges.replace("nc=12","nc=45"),
                    access.replace("role=1","role=9"),access.replace("rights=16","rights=3"),
                    access.replace("queuecheck=12","queuecheck=14")):
            self.assertIsNone(report.decode("Surface M61 "+bad))

    def test_r6_journal(self):
        reserve = ("reserve state=7 attempts=1 order=3 error=0 stride=48 descriptors=321 runs=42 "
                   "attrs=38 candidates=52 protected=1 checked=7 nonwb=4 dropped=1")
        domain = "domain handoff=2 rejected=0 leaves=5 contexts=7 reassigned=1 verified=1"
        air = ("btair general=2 cancel=1 mode=2 filters=0 active=6 policy=0 visible=10 named=2 "
               "hid=0 requests=1 completed=1 cmderr=40101")
        sec = ("btsecurity outgoing=3 incoming=1 requests=1 responses=0 rejected=1 security=0 "
               "smperr=5 pinreq=0 confirms=0 declined=0")
        wlan = "wlan window=3f0c801 aperture=1 stage=8 fault=0 files=7 gate=2 sidbits=20 mmu=2d mhi=0"
        with tempfile.TemporaryDirectory() as d:
            root=Path(d)
            logs=root/"private/var/log"
            logs.mkdir(parents=True)
            lines=["loaded","revision build=6","tablet board=100ff pci=46b3804 fabric=ff",
                   reserve,domain,wlan,air,*([sec]*600)]
            (logs/"surface-m61-07.log").write_text("".join("Surface M61 "+v+"\n" for v in lines))
            r,=report.summaries(report.journals(root))
            self.assertTrue(r["checks"]["wifi_dma_reserved"])
            self.assertTrue(r["checks"]["wifi_table_readback"])
            self.assertTrue(r["checks"]["bt_named_connectable_seen"])
            self.assertTrue(r["checks"]["bt_smp_rejected"])
            self.assertEqual(r["reserve"]["retained_mib"],128)
            self.assertEqual(r["btair"]["cmderr"],0x40101)
            self.assertEqual(r["btsecurity"]["smperr"],5)
        for bad in [reserve.replace("order=3","order=0"), reserve.replace("runs=42","runs=1024"),
                    domain.replace("rejected=0","rejected=14"),sec.replace("smperr=5","smperr=500")]:
            self.assertIsNone(report.decode("Surface M61 "+bad))
        for stage in range(1,10):
            _, row=report.decode("Surface M61 "+reserve.replace("state=7","state="+str(stage)))
            self.assertEqual(bool(row["retained_mib"]),stage==7)

    def test_picker_files(self):
        with tempfile.TemporaryDirectory() as d:
            root=Path(d)
            logs=root/"Users/test/Library/Logs"
            logs.mkdir(parents=True)
            f=logs/"SurfaceBluetooth-r6-00.log"
            f.write_text("Surface M65 finder event=13 result=6 count=0\n"
                         "Surface M65 finder event=15 result=1 count=1\n"
                         "Surface M65 finder event=11 result=0 count=1\n"
                         "Surface M65 finder event=21 result=0 count=0\n"
                         "Surface M65 finder event=10 result=0 count=1 private\n"
                         "Surface M65 finder event=10 result=0 count=1")
            f.chmod(0o600)
            (logs/"SurfaceBluetooth-r6-01.log").symlink_to(f)
            (root/"Users/link").symlink_to(root/"Users/test")
            entry,=report.picker_summary(report.picker_files(root))
            self.assertFalse(entry["classic_paired"])
            self.assertTrue(entry["le_link_seen"])
            self.assertEqual(entry["connectable_reports"],1)
            self.assertIn("gatt-result",entry["events"])
            f.chmod(0o644)
            self.assertEqual(list(report.picker_files(root)),[])

    @unittest.skipUnless(sys.platform=="darwin", "APFS swap")
    def test_picker_offline_upgrade(self):
        import picker
        with tempfile.TemporaryDirectory() as d, patch.object(picker,"signed"):
            root=Path(d)
            (root/"Applications").mkdir()
            (root/"Library/LaunchAgents").mkdir(parents=True)
            old={name:b"original" for name in picker.FILES}
            new={name:b"upgrade" for name in picker.FILES}
            picker.AddPicker(root,old).apply()
            job=picker.UpgradePicker(root,new,old)
            job.agent.write_bytes(b"exists")
            with self.assertRaises(FileExistsError):
                job.apply()
            self.assertEqual(job.agent.read_bytes(),b"exists")
            job.agent.unlink()
            with patch.object(job,"check",side_effect=IOError("readback")), self.assertRaises(IOError):
                job.apply()
            job.prepare()
            self.assertFalse(job.installed)
            job.apply()
            self.assertEqual(picker.payload(job.target),new)
            self.assertFalse(job.agent.exists())
            self.assertFalse(job.parked.exists())
            job.restore()
            job.prepare()
            self.assertEqual(picker.payload(job.target),old)

    def test_picker_manual_migration(self):
        import picker
        with tempfile.TemporaryDirectory() as d, patch.object(picker, "signed"):
            root = Path(d)
            (root/"Applications").mkdir()
            (root/"Library/LaunchAgents").mkdir(parents=True)
            app = {name:b"fixture" for name in picker.FILES}
            picker.AddPicker(root, app).apply()
            job = picker.UpgradePicker(root, app, app)
            job.agent.write_bytes(picker.legacy_agent_content())
            job.agent.chmod(0o644)
            inode = job.agent.stat().st_ino
            with patch.object(job, "check", side_effect=IOError("verify")), self.assertRaises(IOError):
                job.disable_login()
            self.assertEqual(job.agent.stat().st_ino, inode)
            job.disable_login()
            job.disable_login()
            job.check()
            self.assertFalse(job.agent.exists())
            self.assertEqual(job.parked.stat().st_ino, inode)
            self.assertEqual(picker.payload(job.target), app)
            job.restore_login()
            job.parked.write_bytes(b"unrelated")
            with self.assertRaises(FileExistsError):
                job.disable_login()
            self.assertEqual(job.parked.read_bytes(), b"unrelated")
            job.parked.unlink()
            os.link(job.agent, job.parked)
            with self.assertRaises(FileExistsError):
                job.disable_login()
            job.parked.unlink()
            job.agent.rename(job.parked)
            job.agent.symlink_to(job.parked)
            with self.assertRaises(FileExistsError):
                job.disable_login()
            self.assertEqual(job.parked.read_bytes(), picker.legacy_agent_content())
            job.agent.unlink()
            job.parked.rename(job.agent)
            job.apply()
            self.assertFalse(job.agent.exists())
            job.restore()
            self.assertEqual(job.agent.stat().st_ino, inode)

    def test_r5_journal(self):
        smmu = ("smmu step=10 fmt=1 width=20 split=8 span=9 qlog=8 prior=1 flags=f syncs=2 "
                "undo=0 blocks=63 cause=0 fresh=0 live=1 model=0")
        scan = ("btscan inquiries=5 completed=4 classic=0 legacy=50 extended=8 connectable=14 "
                "replies=3 names=2 converted=2 bad=0 adjusted=1 masks=2 vendor=5 scanerr=0")
        pair = ("btpair starts=1 links=1 prompts=1 replies=1 auth=0 ssp=0 secure=0 disconnected=1 "
                "failed=1 last=3605 reason=19")
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            folder = root / "private/var/log"
            folder.mkdir(parents=True)
            data = ["loaded","revision build=5","tablet board=100ff pci=46b3804 fabric=ff",
                    smmu,*([scan]*600),pair]
            (folder/"surface-m61-06.log").write_text("".join("Surface M61 "+x+"\n" for x in data))
            boot, = report.summaries(report.journals(root))
            self.assertEqual(boot["smmu"]["mapped_mib"],126)
            self.assertTrue(boot["checks"]["bt_connectable_seen"])
            self.assertTrue(boot["checks"]["bt_connection_seen"])
            self.assertFalse(boot["checks"]["bt_ssp_complete"])
            self.assertEqual(boot["btpair"]["last"],0x3605)
            self.assertEqual(boot["btpair"]["reason"],19)
        for bad in [smmu.replace("syncs=2","syncs=0"), scan.replace("converted=2","converted=9"),
                    pair.replace("last=3605","last=10000")]:
            self.assertIsNone(report.decode("Surface M61 "+bad))

    def test_evidence(self):
        wlan = "wlan window=3f0c801 aperture=1 stage=16 fault=0 files=7 gate=0 sidbits=20 mmu=0 mhi=1"
        os_line = "btos queries=4 granted=3 listening=1 scripts=1 ok=1 failed=0 restarted=0 refused=0"
        network = "network driver=9 code=0 scans=2 bss=7 connection=1 auth=1 attached=1 server=1"
        def boot(*lines):
            return [{"bootUUID": "A", "eventMessage": "Surface M61 "+line} for line in
                    ("tablet board=100ff pci=46b3804 fabric=ff", *lines)]
        r, = report.summaries(boot(wlan, os_line, network))
        self.assertEqual(r["wlan"]["dma_mib"],128)
        self.assertEqual(r["auto_rotation"], "pending")
        for key in ("bluetool_ready","bluetool_script","wifi_same_bar","wifi_started",
                    "wifi_client","wifi_bss_seen","wifi_scan","wifi_firmware_files"):
            self.assertTrue(r["checks"][key],key)
        for bad in (wlan.replace("3f0","3f1"),wlan.replace("files=7","files=5"),
                    wlan.replace("aperture=1","aperture=70"),os_line.replace("granted=3","granted=5"),
                    network.replace("server=1","server=2")):
            self.assertIsNone(report.decode("Surface M61 "+bad))
        stop, = report.summaries(boot(wlan.replace("stage=16","stage=8").replace("gate=0","gate=2")))
        self.assertEqual(stop["wlan"]["dma_gate"], "translation-active")
        self.assertFalse(stop["checks"]["wifi_started"])
        self.assertFalse(stop["checks"]["wifi_client"])

    def test_keeps_non_radio_flags(self):
        d = {"com.apple.bluetoothd":True,"unrelated":True,"already-active":False}
        for fmt in (plistlib.FMT_XML,plistlib.FMT_BINARY):
            result = svc.overrides(plistlib.dumps(d,fmt=fmt))
            self.assertEqual(plistlib.loads(result),{**d,**svc.CHANGES})
            with self.assertRaises(ValueError):
                svc.overrides(result)

    def test_transaction(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory).resolve()/"data"
            cfg = root/svc.OVERRIDES
            cfg.parent.mkdir(parents=True)
            cfg.write_bytes(plistlib.dumps({"com.apple.bluetoothd": True,"ignored": True}))
            cfg.chmod(0o644)
            raw = cfg.read_bytes()
            payload={k:k.encode() for k in svc.FILES}
            job=svc.Update(root,payload,svc.sha(raw),root.parent/"backup")
            job.save()
            for checkpoint in (1, 4, len(payload)+1):
                count = [0]
                def fail(*args):
                    count[0]+=1
                    if count[0]==checkpoint:
                        raise IOError("interrupt")
                    svc.Update.put(*args)
                with patch.object(job,"put",fail), self.assertRaises(IOError):
                    job.apply()
                self.assertEqual(cfg.read_bytes(),raw)
                self.assertFalse(any((root/n).exists() for n in payload))
            with patch.object(job,"check",side_effect=OSError("readback")), self.assertRaises(OSError):
                job.apply()
            self.assertEqual(cfg.read_bytes(),raw)
            job.apply()
            job.check()
            self.assertEqual(stat_mode(root/"usr/local/etc/x1e-wifi/wpa_supplicant.conf"),0o600)
            job.restore()
            self.assertEqual(cfg.read_bytes(),raw)
            (root/"usr").symlink_to(directory)
            with self.assertRaises(ValueError):
                job.apply()
            self.assertFalse((root.parent/"local").exists())

    def test_reject_live_mount(self):
        with self.assertRaises(ValueError):
            svc.Update(Path("/"), {}, "", Path("."))


def stat_mode(p):
    return p.stat().st_mode & 0o777

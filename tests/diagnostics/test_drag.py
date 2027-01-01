# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
import json
import math
import os
from pathlib import Path
import runpy
import subprocess
import tempfile
import unittest

report=runpy.run_path(str(Path(__file__).resolve().parents[2]/"diagnostics/drag_report.py"))["analyze"]


def sample():
    ts=[1_000_000+round(i*1e6/60) for i in range(900)]
    return dict(version=30,start=ts[0],end=16_000_000,hz=60,manual=0,release=0,misses=0,
                moves=ts,frames=[[i+1,t+100,t+200,64,i,0] for i,t in enumerate(ts)])


class TestDrag(unittest.TestCase):
    def test_a_drag_by_hand(self):
        s=sample()
        a=report(s)["automatic"]
        self.assertEqual((a["updates"],a["not_copied_by_gpu"],a["tier_a"],a["review"]),(900,0,True,[]))
        # A drag by hand: flips at every refresh, a move now and then, and one pause.
        s["version"]=91
        s.update(manual=s["start"]+15_100_000,release=s["start"]+17_100_000)
        begin=s["manual"]
        for i in range(120):
            if 50<=i<59: continue
            at=begin+round(i*1e6/60)
            s["frames"].append([len(s["frames"])+1,at+100,at+200,64,900+i,0])
            if not i%6: s["moves"].append(at)
        m=report(s)["manual"]
        self.assertEqual((m["panel"]["flips"],[p["ms"] for p in m["panel"]["pauses"]]),(111,[166.7]))
        self.assertLess(m["effective_fps"],12)

    def test_window_that_stands_still_is_no_pause(self):
        """27.3-0.0.7: the test's own path has the window stand for 50 ms in the top left corner."""
        def run(late=()):
            start,moves,frames,last=1_000_000,[],[],None
            for i in range(1800):
                at=start+round(i*1e6/120)
                angle=(at-start)/1e6*2.4
                p=(round(20+760*(.5+.42*math.cos(angle))),round(20+360*(.5+.42*math.sin(angle*1.3))))
                if p==last or any(a<=at-start<b for a,b in late): continue
                last=p
                moves.append(at)
                frames.append([len(frames)+1,at+100,at+9000,64,0,1])
            return report(dict(version=69,start=start,end=start+15_000_000,hz=120,manual=0,release=0,misses=0,moves=moves,frames=frames,
                               screen_pt=[1440,960],window_pt=[640,481],motion="native-eaa3489-timer-v1"))["automatic"]
        a=run()
        self.assertEqual(round(a["intervals"]["max_ms"]),50)
        self.assertIn(50.0,a["moving"]["stood_still_ms"])
        self.assertLess(a["moving"]["intervals"]["max_ms"],17)
        self.assertGreater(a["moving"]["intervals"]["one_pct_low_fps"],a["intervals"]["one_pct_low_fps"])
        # The same time without a frame where the window has to move is still a pause, also right beside the corner.
        for begin in (3_000_000,6_700_000):
            a=run([(begin,begin+50_000)])
            self.assertGreater(a["moving"]["intervals"]["max_ms"],50,begin)

    @unittest.skipUnless(os.getenv("SURFACE_DRAG_OPEN"),"shows windows for four seconds: SURFACE_DRAG_OPEN=1")
    def test_opens(self):
        """The program itself against the driver's own client. rc15 to rc23 could not open it on the Surface."""
        here=Path(__file__).resolve().parent
        with tempfile.TemporaryDirectory() as home:
            home=Path(home)
            (home/"Library").mkdir()
            subprocess.run(["clang++","-std=c++17","-O1","-c",str(here/"drag_broker.cpp"),"-o",str(home/"broker.o")],check=True)
            subprocess.run(["clang","-O1","-fobjc-arc",str(here/"drag_open.m"),str(home/"broker.o"),"-lc++","-framework","Cocoa","-framework","IOKit",
                            "-framework","CoreVideo","-framework","QuartzCore","-o",str(home/"open")],check=True)
            out=subprocess.run([str(home/"open")],env=dict(os.environ,CFFIXED_USER_HOME=str(home)),capture_output=True,text=True,timeout=40)
            self.assertIn("PASS SurfaceDrag open",out.stdout,out.stderr)
            log,=(home/"Library/Logs").glob("SurfaceDrag-*.json")
            a=report(json.loads(log.read_text()))["automatic"]
            self.assertEqual(a["not_copied_by_gpu"],0)

    def test_tiers_and_manual(self):
        s=sample()
        s.update(manual=17_000_000,release=20_000_000)
        s["moves"] += [s["manual"],20_000_001]
        result=report(s)
        self.assertTrue(result["automatic"]["tier_a"])
        self.assertTrue(result["automatic"]["tier_b"])
        self.assertAlmostEqual(result["automatic"]["effective_fps"],60)
        self.assertFalse(result["visual_and_gpu_verified"])
        self.assertEqual(result["manual"]["later_moves"],1)
        self.assertIsNone(result["manual"]["tier_b"])

    def test_frames_that_somebody_else_copied(self):
        s=sample()
        auto=report(s)["automatic"]
        self.assertEqual((auto["move_to_submit"]["p95_ms"],auto["submit_to_confirmation"]["max_ms"]),(0.1,0.1))
        self.assertEqual([r["gpu_jobs_delta"] for r in auto["thirds"]],[299]*3)
        for row in s["frames"][300:600]: row[3:5]=[0,300]
        auto=report(s)["automatic"]
        self.assertEqual((auto["not_copied_by_gpu"],auto["gpu_jobs_all_thirds"]),(300,False))
        self.assertEqual(auto["review"],["no GPU work counted in one or more thirds","frames that the GPU did not copy"])

    def test_no_motion_or_tail(self):
        s=sample()
        s["moves"]=s["moves"][:600]
        r=report(s)["automatic"]
        self.assertEqual((r["unmatched"],r["effective_fps"]),(300,40))
        self.assertGreater(r["tail_ms"],5000)
        self.assertIn("pause over 50 ms",r["review"])
        self.assertFalse(r["tier_b"])
        s["moves"]=[]
        self.assertIsNone(report(s)["automatic"]["tier_b"])

    def test_but_not_a(self):
        s=sample()
        ts=[1_000_000+round(i*1e6/56) for i in range(840)]
        s.update(moves=ts, frames=[[i+1,t+1,t+2,64,i,0] for i,t in enumerate(ts)])
        r=report(s)["automatic"]
        self.assertTrue(r["tier_b"])
        self.assertFalse(r["tier_a"])

    def test_rejects_gaps_double_reports_and_resets(self):
        for field in (0,2,3):
            s=sample()
            s["frames"][2][field]=[2,0,1,128][field]
            with self.assertRaises(ValueError):
                report(s)
        for field,value in ((4,0),(5,1)):
            s=sample()
            s["frames"][300][field]=value
            self.assertIsNone(report(s)["automatic"]["tier_b"])
        s=sample()
        del s["frames"][100]
        self.assertIsNone(report(s)["automatic"]["tier_b"])
        s=sample()
        s["misses"]=1
        self.assertIsNone(report(s)["automatic"]["tier_b"])

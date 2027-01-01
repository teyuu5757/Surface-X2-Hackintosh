# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
import json
import math
import os
from pathlib import Path
import re
import runpy
import subprocess
import tempfile
import unittest

report=runpy.run_path(str(Path(__file__).resolve().parent/"drag_report.py"))["analyze"]


def sample():
    ts=[1_000_000+round(i*1e6/60) for i in range(900)]
    return dict(version=30,start=ts[0],end=16_000_000,hz=60,manual=0,release=0,misses=0,
                moves=ts,frames=[[i+1,t+100,t+200,97,i,1] for i,t in enumerate(ts)])


class TestDrag(unittest.TestCase):
    def test_native_route_frames(self):
        """rc24: route 64 alone is the GPU's copy behind WindowServer's rendering; nobody sends the other route's counters."""
        s=sample()
        s["version"]=54
        for row in s["frames"]: row[3]=64
        a=report(s)["automatic"]
        self.assertEqual((a["native_route_updates"],a["unknown_routes"],a["observed_cpu_routes"],a["tier_a"]),(900,0,0,True))
        self.assertFalse([r for r in a["review"] if "counters" in r or "unattributed" in r])
        # A drag by hand: flips at every refresh, a move now and then, and one pause.
        s["version"]=85
        s.update(manual=s["start"]+15_100_000,release=s["start"]+17_100_000)
        begin=s["manual"]
        for i in range(120):
            if 50<=i<59: continue
            at=begin+round(i*1e6/60)
            s["frames"].append([len(s["frames"])+1,at+100,at+200,64,900+i,1])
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
            self.assertEqual((a["native_route_updates"],a["unknown_routes"]),(a["updates"],0))

    def test_costs_need_a_unique_motion_and_store(self):
        s=sample()
        # Version, 10 timings and 9 counters. Middle flip has no new motion.
        row=[1,1,1000,9000,110,12,8,8200,5,77,2,1,1,4,1,2,16,1,3,40,276]
        s["costs"]=[row,[2]+row[1:],[3]+row[1:]]
        del s["moves"][1]
        a=report(s)["automatic"]["command_costs"]
        self.assertEqual((a["matched"],a["missing"]),(2,897))
        self.assertEqual(a["stages"]["completion_wait"]["p50_ms"],8.2)
        self.assertEqual(a["counts"]["shared_reads"],4)
        self.assertEqual(a["denied_commands"]["overlap"],2)
        self.assertEqual(a["by_first_replay"]["unsupported/uber/stage-20"]["commands"],2)
        for invalid in [row,[901]+row[1:],[4,2]+row[2:],[4,1,60_000_001]+row[3:]]:
            s["costs"]=[row,invalid]
            with self.assertRaises(ValueError): report(s)
        s["costs"]=[row]
        s["frames"][0][3]=1
        with self.assertRaises(ValueError): report(s)

    def test_attachment_reason_survives_pipeline_and_partial_load(self):
        s=sample()
        # Store was rejected before the first unsupported shader was bound.
        row=[1,1]+[0]*19
        row[16]=512|4096|16384|32768
        row[17]=7|(6<<8)
        row[20]=20|(4<<8)|(6<<12)
        s["costs"]=[row]
        x=report(s)["automatic"]["command_costs"]
        self.assertEqual(x["target_regions"],dict(same_target=1,queued=1,loaded=1))
        self.assertEqual(x["denied_commands"]["input_alias"],1)
        self.assertEqual(x["by_first_replay"]["attachment/store_action/shadow/stage-20/sample"]["commands"],1)
        row[17]=7
        row[20]=row[16]=0
        old=report(s)["automatic"]["command_costs"]
        self.assertNotIn("target_regions",old)
        self.assertEqual(old["by_first_replay"]["attachment"]["commands"],1)

    def test_early_replay_names_its_limit(self):
        s=sample()
        # Queue full, then an event. The third lost its write table behind
        # an unsupported shader, which must stay the first cause.
        rows=[[i+1,1]+[0]*19 for i in range(3)]
        rows[0][17]=4|(1<<8)
        rows[1][17]=4|(6<<8)
        rows[1][14]=6<<12
        rows[2][17]=1
        rows[2][20]=20|(8<<8)
        rows[2][14]=5|(9<<12)
        s["costs"]=rows
        x=report(s)["automatic"]["command_costs"]
        self.assertEqual(set(x["by_first_replay"]),{"early/queue_encoders","early/event","unsupported/other/stage-20"})
        self.assertEqual(x["tracking_lost"],dict(event=1,write_table=1))
        self.assertEqual(x["counts"]["split_attempts"],5)
        # r30c sent neither field.
        rows[0][17]=4
        rows[1][14]=rows[2][14]=0
        rows[1][17]=0
        old=report(s)["automatic"]["command_costs"]
        self.assertIn("early",old["by_first_replay"])
        self.assertNotIn("tracking_lost",old)
        rows[1][14]=15<<12
        with self.assertRaises(ValueError): report(s)

    def test_pending_inputs_and_first_failure(self):
        s=sample()
        rows=[[i+1,1]+[0]*19 for i in range(4)]
        rows[0][17]=6|(15<<8)
        rows[1][17]=6|((32+23)<<8)
        rows[2][17]=6|(200<<8)
        rows[3][17]=6
        # Two kinds of buffer in one command, above three replays.
        rows[0][18]=3|(5<<12)
        rows[1][18]=1|(8<<12)
        s["costs"]=rows
        x=report(s)["automatic"]["command_costs"]
        self.assertEqual(set(x["by_first_replay"]),{"other/submission","other/vertex","other/unknown","other"})
        self.assertEqual(x["pending_inputs"],dict(shadow_copy=1,caller_pages=0,managed=1,unidentified=1))
        self.assertEqual(x["counts"]["replayed"],4)
        # r30c sent none of these.
        for r in rows: r[17]&=255;r[18]&=4095
        x=report(s)["automatic"]["command_costs"]
        self.assertEqual(set(x["by_first_replay"]),{"other"})
        self.assertNotIn("pending_inputs",x)

    def test_input_conflicts_and_unused_reads(self):
        s=sample()
        rows=[[i+1,1]+[0]*19 for i in range(4)]
        # The same buffer, once behind a shader nobody could read.
        rows[0][15]=2|(1<<12)
        rows[1][15]=1|(9<<12)
        # Pixels read for a command without a single GPU draw, and with one.
        for r,draws in ((rows[1],0),(rows[2],0),(rows[3],2)):
            r[8]=73000;r[12]=draws;r[19]=21600
        s["costs"]=rows
        x=report(s)["automatic"]["command_costs"]
        self.assertEqual(x["input_conflicts"],dict(same_buffer=2,shared_pages=0,written_texture=0,unknown_access=1))
        self.assertEqual(x["counts"]["shared_reads"],3)
        self.assertEqual((x["unused_reads"]["commands"],x["unused_reads"]["kib"]),(2,43200))
        self.assertEqual(x["unused_reads"]["read"]["max_ms"],73.0)
        for r in rows: r[15]&=4095;r[19]=0
        x=report(s)["automatic"]["command_costs"]
        self.assertFalse({"input_conflicts","unused_reads"}&set(x))

    def test_trace_reasons(self):
        source=(Path(__file__).resolve().parents[2]/"drivers/gpu/metal-plugin/SurfaceDraw.h").read_text()
        table=source.split("traceReasons[]={",1)[1].split("};",1)[0]
        names=[s.strip().strip('"') for s in table.split(",")]
        module=runpy.run_path(str(Path(__file__).resolve().parent/"drag_report.py"))
        self.assertEqual(names,[s.strip() for s in module["TRACE_REASONS"].split(",")])
        self.assertLessEqual(len(names),64)
        # Every reason either class can give at a draw is listed.
        folder=Path(__file__).resolve().parents[2]/"drivers/gpu/metal-plugin"
        trace=(folder/"SurfaceTrace.h").read_text().split("class Graph",1)[1]
        used=set(re.findall(r'fail\("([a-z ]+)"\)',trace))
        used|={"pack "+s for s in re.findall(r'refuse\("([a-z ]+)"\)',(folder/"SurfaceProgram.h").read_text())}
        self.assertEqual(used,set(names))
        s=sample()
        rows=[[i+1,1]+[0]*19 for i in range(3)]
        rows[0][17]=6|(64<<8)
        rows[1][17]=6|((128+len(names)-1)<<8)
        rows[2][17]=6|((64+len(names))<<8)
        s["costs"]=rows
        x=report(s)["automatic"]["command_costs"]["by_first_replay"]
        self.assertEqual(set(x),{"other/trace_"+names[0].replace(" ","_"),
                                 "other/trace_vertex_"+names[-1].replace(" ","_"),"other/unknown"})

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

    def test_counter_windows(self):
        s=sample()
        s["counters"]=[[t]+[i]*32 for i,t in enumerate(range(1_000_000,16_000_001,250000))]
        auto=report(s)["automatic"]
        self.assertEqual(auto["windowserver"]["shader_jobs_delta"],899)
        self.assertEqual(auto["move_to_submit"]["p95_ms"],0.1)
        self.assertEqual(auto["submit_to_confirmation"]["max_ms"],0.1)
        self.assertTrue(auto["shader_progress_all_thirds"])
        self.assertIn("CPU texture processing",auto["review"])
        self.assertIn("failed or skipped commands",auto["review"])
        self.assertIn("compatibility encoder work",auto["review"])
        for row in s["frames"][300:600]:
            row[4]=300
        self.assertFalse(report(s)["automatic"]["shader_progress_all_thirds"])
        self.assertEqual(auto["windowserver"]["counter_delta"]["retired"],60)
        self.assertEqual([r["counter_delta"]["compatdraw"] for r in auto["thirds"]],[20]*3)
        self.assertEqual([r["shader_jobs_delta"] for r in auto["thirds"]],[299]*3)
        # A gap in front-end reporting cannot support a coverage claim.
        del s["counters"][3:14]
        self.assertIsNone(report(s)["automatic"]["thirds"][0]["counter_delta"])
        s["counters"][-1][3]=0
        self.assertTrue(report(s)["gaps"])
        s["counters"][2].pop()
        with self.assertRaises(ValueError):
            report(s)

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
        s.update(moves=ts, frames=[[i+1,t+1,t+2,114,i,1] for i,t in enumerate(ts)])
        r=report(s)["automatic"]
        self.assertTrue(r["tier_b"])
        self.assertFalse(r["tier_a"])
        self.assertEqual(r["observed_cpu_routes"],840)

    def test_rejects_gaps_double_reports_and_resets(self):
        for field in (0,2,3):
            s=sample()
            s["frames"][2][field]=[2,0,1,128][field]
            with self.assertRaises(ValueError):
                report(s)
        for field in (4,5):
            s=sample()
            s["frames"][300][field]=0
            self.assertIsNone(report(s)["automatic"]["tier_b"])
        s=sample()
        del s["frames"][100]
        self.assertIsNone(report(s)["automatic"]["tier_b"])
        s=sample()
        s["misses"]=1
        self.assertIsNone(report(s)["automatic"]["tier_b"])

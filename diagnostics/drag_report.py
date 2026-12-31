#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Evaluate SurfaceDrag's results, r30 and later. Timing alone never proves composition.

Results of the first GPU route (to rc14) also say what each command cost and what WindowServer counted:
deprecated/gpu/diagnostics/drag_report.py reads those."""
import argparse
import bisect
import json
import math
from pathlib import Path
import runpy

# Keep Guoguang's tiers and slowest-one-percent calculation, not the X1E
# trace format. Surface timestamps are microseconds at main flip confirmation.
pacing = runpy.run_path(str(Path(__file__).resolve().parent / "frame-pacing/report.py"))


def require(ok):
    if not ok:
        raise ValueError("invalid drag trace")


def stamp(value):
    return type(value) is int and 0 <= value < 2**63


# The way of a frame that the GPU copied to the panel's picture (Broker.h, PresentationLog::copied).
COPIED = 64


def summarize(frames, start, end, gaps):
    receipts = [r for r in frames if start <= r[1] <= r[2] <= end]
    jobs = None if gaps or len(receipts)<2 else receipts[-1][4]-receipts[0][4]
    return dict(gpu_jobs_delta=jobs, main_flips=len(receipts))


def latency(intervals_us):
    if not intervals_us:
        return None
    ordered = sorted(intervals_us)
    return {name: ordered[(len(ordered)*q-1)//100]/1000
            for name,q in (("p50_ms",50),("p95_ms",95),("p99_ms",99),("max_ms",100))}


def path(data):
    """Where the test puts its window at a time in microseconds, in points, before it rounds to whole ones.

    The path of native_window_drag.m (eaa3489). The height that the Dock and the menu bar leave is not in the file: the
    whole screen's is taken, which makes the window seem faster than it is, never slower.
    """
    if data.get("motion") not in ("native-eaa3489-timer-v1", "native-eaa3489-link-v1") or not data.get("screen_pt"):
        return None
    width, height = data["screen_pt"][0]-640-40, data["screen_pt"][1]-480-40
    def at(us):
        angle = (us-data["start"])/1e6*2.4
        return .42*width*math.cos(angle), .42*height*math.sin(angle*1.3)
    return at


def stands_still(at, a, b, period):
    """No whole point of movement was due between the moves at A and B: the window was where it had to be.

    27.3-0.0.7: at 6.52 s, in the top left corner, the path turns in both directions at once and the window stands for
    50 ms. Up to 27.3-0.0.6 this was taken for a pause of WindowServer.
    """
    if at is None or b-a <= 1.5*period:
        return False
    x, y = at(a)
    steps = [a+(b-period-a)*i/16 for i in range(17)]
    return all(abs(at(t)[0]-x) < 1 and abs(at(t)[1]-y) < 1 for t in steps)


def interval(frames, moves, start, end, hz, gaps, at=None):
    still = set()       # the updates before which the window stood still
    valid, unmatched, other = [], 0, 0
    to_submit, to_confirm = [], []
    previous = bisect.bisect_left(moves, start)
    for seq, submit, confirm, route, jobs, epoch in frames:
        if not start <= submit <= confirm <= end:
            continue
        count = bisect.bisect_right(moves, submit)
        # One new movement notification can support at most one main
        # update. A consumed event cannot be reused for an unrelated flip.
        if count <= previous:
            unmatched += 1
            continue
        # Last AppKit notification before this submit. This is only an
        # association, not a hardware mouse-to-photon latency measurement.
        to_submit.append(submit-moves[count-1])
        to_confirm.append(confirm-submit)
        if previous and valid and stands_still(at, moves[previous-1], moves[previous], 1e6/hz):
            still.add(len(valid))
        previous = count
        valid.append(confirm)
        other += route != COPIED
    deltas = [(b - a) / 1000 for a, b in zip(valid, valid[1:])]
    stats = pacing["interval_stats"](deltas, hz)
    due = [d for i, d in enumerate(deltas, 1) if i not in still]
    moving = dict(intervals=pacing["interval_stats"](due, hz), stood_still_ms=[round(deltas[i-1], 1) for i in sorted(still)])
    full = len(valid) * 1e6 / (end - start)
    start_ms = ((valid[0] if valid else end) - start) / 1000
    end_ms = (end - (valid[-1] if valid else start)) / 1000
    def grade(level):
        if gaps or not deltas or end-start<15_000_000:
            return None
        # Do not cut freezes at the ends out of the average or percentiles.
        # Edge waits are reported separately; no fabricated boundary frames.
        check = dict(stats, avg_fps=min(full, stats["avg_fps"]))
        return pacing["tier_"+level](check, hz)[0]
    if not gaps and due and end-start>=15_000_000:
        for level in "ba":
            moving["tier_"+level], moving["checks_"+level] = pacing["tier_"+level](moving["intervals"], hz)
    edges=[start+(end-start)*i//3 for i in range(4)]
    thirds=[summarize(frames,a,b,gaps) for a,b in zip(edges,edges[1:])]
    sustained=all(s["gpu_jobs_delta"] is not None and s["gpu_jobs_delta"]>0 for s in thirds)
    review=[]
    if gaps or not deltas:
        review.append("insufficient timing records")
    if any(d>50 for d in due+[start_ms,end_ms]):
        review.append("pause over 50 ms")
    if not sustained:
        review.append("no GPU work counted in one or more thirds")
    if other:
        review.append("frames that the GPU did not copy")
    return dict(intervals=stats, moving=moving, updates=len(valid), effective_fps=full,
                thirds=thirds, gpu_jobs_all_thirds=sustained,
                move_to_submit=latency(to_submit), submit_to_confirmation=latency(to_confirm),
                review=review,
                unmatched=unmatched, not_copied_by_gpu=other, first_wait_ms=start_ms, tail_ms=end_ms,
                over16_pct=100*sum(d > 16 for d in deltas)/len(deltas) if deltas else None,
                stalls50=sum(d > 50 for d in deltas+[start_ms, end_ms]),
                tier_b=grade("b"), tier_a=grade("a"))


def panel(frames, start, end, hz):
    """Every flip in the time, whatever moved. While the user drags, AppKit
    reports a move ten times a second (rc24 on the Surface), and counting one
    update for each made 7 FPS of 35."""
    shown = [f[2] for f in frames if start <= f[2] <= end]
    deltas = [(b-a)/1000 for a, b in zip(shown, shown[1:])]
    return dict(flips=len(shown), flips_per_second=len(shown)*1e6/(end-start), intervals=pacing["interval_stats"](deltas, hz),
                pauses=[dict(at_us=b, after_start_s=round((b-start)/1e6, 3), ms=round((b-a)/1000, 1))
                        for a, b in zip(shown, shown[1:]) if b-a >= 30000])


def analyze(data):
    require(isinstance(data, dict) and data.get("version") in range(30,1000))
    start,end,manual,release,misses = (data.get(k) for k in ("start","end","manual","release","misses"))
    hz=data.get("hz")
    require(type(hz) in (int,float) and 1 < hz <= 240)
    require(all(map(stamp, (start,end,manual,release,misses))) and end-start==15_000_000)
    require((not manual or end<=manual) and (not release or manual and manual<=release))
    moves,frames=data.get("moves"),data.get("frames")
    require(isinstance(moves,list) and isinstance(frames,list) and all(map(stamp,moves)))
    require(all(a<=b for a,b in zip(moves,moves[1:])))
    prev=None
    gaps=bool(misses)
    for row in frames:
        require(isinstance(row,list) and len(row)==6 and all(map(stamp,row)))
        seq,submitted,confirmed,route,jobs,epoch=row
        require(0<seq<=0xffffffff and submitted<=confirmed and route<128)
        if prev:
            require(prev[0]<seq and prev[1]<=submitted and prev[2]<confirmed)
            gaps |= seq!=prev[0]+1 or epoch!=prev[5] or jobs<prev[4]
        prev=row
    result=dict(gaps=gaps, target_hz=hz,
                automatic=interval(frames,moves,start,end,hz,gaps,path(data)), manual=None,
                evidence="motion-correlated DPU timing only", visual_and_gpu_verified=False)
    result["automatic"]["panel"]=panel(frames,start,end,hz)
    result["sampling"]={k:data[k] for k in ("polls","poll_us","max_poll_us","display_hz","screen_pt",
                                             "scale","window_pt","motion","initially_active") if k in data}
    if manual and release>manual:
        result["manual"]=interval(frames,moves,manual,release,hz,gaps)
        result["manual"]["panel"]=panel(frames,manual,release,hz)
        result["manual"]["duration_s"]=(release-manual)/1e6
        result["manual"]["later_moves"]=len(moves)-bisect.bisect_right(moves,release)
    return result


if __name__=="__main__":
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("log",type=Path)
    print(json.dumps(analyze(json.loads(parser.parse_args().log.read_text())),indent=2))

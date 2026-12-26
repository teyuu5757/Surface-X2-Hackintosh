#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Evaluate r30 SurfaceDrag observations. Timing alone never proves composition."""
import argparse
import bisect
import json
from pathlib import Path
import runpy

# Keep Guoguang's tiers and slowest-one-percent calculation, not the X1E
# trace format. Surface timestamps are microseconds at main flip confirmation.
pacing = runpy.run_path(str(Path(__file__).resolve().parents[1] / "frame-pacing/report.py"))


def require(ok):
    if not ok:
        raise ValueError("invalid r30 drag trace")


def stamp(value):
    return type(value) is int and 0 <= value < 2**63


# Matches MetalClient selector 34. These are asynchronous cumulative
# samples. Do not attribute any one sample to an individual displayed frame.
FIELDS = ("offered completed failed nopixels compatdraw drawerr cpuread cpuwrite convert bridge "
          "loadfail samplefail dispatch dispatcherr copy copyerr mipmap miperr gpublit forwarded "
          "skipped mixedok wcommit retired history fresh unknown cmderr alpha floatsdr shadow blur").split()


def summarize(frames, counters, start, end, gaps):
    receipts = [r for r in frames if start <= r[1] <= r[2] <= end]
    samples = [r for r in counters if start <= r[0] <= end]
    jobs = None if gaps or len(receipts)<2 else receipts[-1][4]-receipts[0][4]
    delta = None
    if len(samples)>=2 and not gaps and all(
            b-a<=750000 for a,b in zip([start]+[s[0] for s in samples], [s[0] for s in samples]+[end])):
        delta = {name:samples[-1][i]-samples[0][i] for i,name in enumerate(FIELDS,1)}
    return dict(shader_jobs_delta=jobs, counter_delta=delta, main_flips=len(receipts),
                counter_samples=len(samples))


def latency(intervals_us):
    if not intervals_us:
        return None
    ordered = sorted(intervals_us)
    return {name: ordered[(len(ordered)*q-1)//100]/1000
            for name,q in (("p50_ms",50),("p95_ms",95),("p99_ms",99),("max_ms",100))}


def command_costs(samples, count):
    # Only the completing command associated with a matched main flip.
    # Drain includes replay/read/selector 21/upload. Commit-to-flush can
    # include CPU rasterization, queue delay AND thread scheduling.
    times="encode total_before_flush drain replay_encode commit completion_wait texture_read gpu_roundtrip upload sync_to_surface".split()
    counts="original_draws compat_calls split_attempts shared_reads blocked first replayed shared_read_kib pipeline".split()
    cause="none unsupported mixed_slots barrier early dependency other attachment".split()
    family="unknown uber simple_texture alpha shadow blur composite simple_color other".split()
    checks=("unknown no_target size format layout resolve store_action load_action visibility "
            "render_area tiling depth_stencil extra_color aliased_color sample_positions").split()
    flags=("layout shadow prefix busy overlap writer lock changed limit same_target geometry "
           "blend input_alias input_layout").split()
    detail=("unknown limit varying_flow control_flow read gather sample math convert clamp "
            "half other_call opcode signature constants reserved").split()
    hist={}
    for row in samples:
        pipe=row[19]
        kind=(pipe>>8)&15
        why,check=row[16]&255,row[16]>>8
        label=cause[why] if why<len(cause) else "unknown"
        if label=="attachment" and check:
            label+="/"+(checks[check] if check<len(checks) else "unknown")
        if pipe:
            label+=f"/{family[kind] if kind<len(family) else 'unknown'}/stage-{pipe&255}"
            if pipe>>12:
                label+="/"+detail[(pipe>>12)&15]
        item=hist.setdefault(label,dict(commands=0,replay_encode_us=0,commit_to_flush_us=0))
        item["commands"]+=1
        item["replay_encode_us"]+=row[4]
        item["commit_to_flush_us"]+=row[2]
    # These bits record enqueue, never completion. Keep r30b reports stable.
    extra={}
    if any(s[15]&0xfe00 or s[16]>>8 for s in samples):
        extra["target_regions"]={name:sum(bool(s[15]&bit) for s in samples)
                                 for name,bit in (("same_target",512),("queued",16384),("loaded",32768))}
    return dict(matched=len(samples),missing=count-len(samples),**extra,
                stages={name:latency([s[i] for s in samples]) for i,name in enumerate(times,1)},
                counts={name:sum(s[i] for s in samples) for i,name in enumerate(counts,11)
                        if name not in ("blocked","first","pipeline")},
                denied_commands={name:sum(bool(s[15]&(1<<i)) for s in samples) for i,name in enumerate(flags) if i<9 or (extra and i!=9)},
                by_first_replay=hist,
                scope="Motion-matched final commands only. Timings overlap. Completion includes scheduling. "
                      "First replay groups commands, not time spent in a specific shader.")


def interval(frames, moves, start, end, hz, gaps, counters, costs):
    valid, unmatched, cpu, mixed, missing = [], 0, 0, 0, 0
    measured=[]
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
        previous = count
        valid.append(confirm)
        if costs is not None and seq in costs:
            measured.append(costs[seq])
        if not route & 32 or not route & 31:
            missing += 1
        if route & 30:
            cpu += 1
        if route & 1:
            mixed += 1
    deltas = [(b - a) / 1000 for a, b in zip(valid, valid[1:])]
    stats = pacing["interval_stats"](deltas, hz)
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
    edges=[start+(end-start)*i//3 for i in range(4)]
    thirds=[summarize(frames,counters,a,b,gaps) for a,b in zip(edges,edges[1:])]
    sustained=all(s["shader_jobs_delta"] is not None and s["shader_jobs_delta"]>0 for s in thirds)
    counts=summarize(frames,counters,start,end,gaps)
    delta=counts["counter_delta"]
    review=[]
    if gaps or not deltas:
        review.append("insufficient timing records")
    if any(d>50 for d in deltas+[start_ms,end_ms]):
        review.append("pause over 50 ms")
    if not sustained:
        review.append("shader progress unconfirmed in one or more thirds")
    if missing:
        review.append("unattributed final store")
    if cpu:
        review.append("CPU work indicated by final store")
    if delta is None:
        review.append("missing WindowServer counters")
    else:
        if any(delta[k] for k in ("failed","drawerr","dispatcherr","copyerr","miperr","skipped","cmderr")):
            review.append("failed or skipped commands")
        if any(delta[k] for k in ("compatdraw","dispatch","copy","mipmap")):
            review.append("compatibility encoder work")
        if any(delta[k] for k in ("cpuread","cpuwrite","convert","bridge")):
            review.append("CPU texture processing")
        if delta["unknown"]:
            review.append("unresolved texture dependencies")
        if not delta["completed"]:
            review.append("no completed original draw reported")
    profile={} if costs is None else {"command_costs":command_costs(measured,len(valid))}
    return dict(intervals=stats, updates=len(valid), effective_fps=full, **profile,
                thirds=thirds, windowserver=counts, shader_progress_all_thirds=sustained,
                move_to_submit=latency(to_submit), submit_to_confirmation=latency(to_confirm),
                review=review,
                unmatched=unmatched, observed_cpu_routes=cpu, observed_gpu_routes=mixed,
                unknown_routes=missing, first_wait_ms=start_ms, tail_ms=end_ms,
                over16_pct=100*sum(d > 16 for d in deltas)/len(deltas) if deltas else None,
                stalls50=sum(d > 50 for d in deltas+[start_ms, end_ms]),
                tier_b=grade("b"), tier_a=grade("a"))


def analyze(data):
    require(isinstance(data, dict) and data.get("version")==30)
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
    counters=data.get("counters",[])
    require(isinstance(counters,list))
    prev=None
    for row in counters:
        require(isinstance(row,list) and len(row)==1+len(FIELDS) and stamp(row[0]))
        require(all(stamp(v) and v<=0xffffffff for v in row[1:]))
        if prev:
            require(row[0]>prev[0])
            gaps |= any(a>b for a,b in zip(prev[1:],row[1:]))
        prev=row
    costs=None
    if "costs" in data:
        require(isinstance(data["costs"],list) and stamp(data.get("cost_misses",0)))
        costs={}
        matched={r[0] for r in frames if r[3]&32}
        for row in data["costs"]:
            require(isinstance(row,list) and len(row)==21 and all(map(stamp,row)))
            seq=row[0]
            require(seq in matched and seq not in costs and row[1]==1)
            require(max(row[2:12])<=60_000_000 and max(row[12:])<=65535)
            costs[seq]=row[1:]
    result=dict(gaps=gaps, target_hz=hz,
                automatic=interval(frames,moves,start,end,hz,gaps,counters,costs), manual=None,
                evidence="motion-correlated DPU timing only", visual_and_gpu_verified=False)
    result["sampling"]={k:data[k] for k in ("polls","poll_us","max_poll_us","display_hz","screen_pt",
                                             "scale","window_pt","motion","initially_active") if k in data}
    result["counter_scope"]="WindowServer cumulative samples, reported with ~1 s delay"
    if manual and release>manual:
        result["manual"]=interval(frames,moves,manual,release,hz,gaps,counters,costs)
        result["manual"]["duration_s"]=(release-manual)/1e6
        result["manual"]["later_moves"]=len(moves)-bisect.bisect_right(moves,release)
    return result


if __name__=="__main__":
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("log",type=Path)
    print(json.dumps(analyze(json.loads(parser.parse_args().log.read_text())),indent=2))

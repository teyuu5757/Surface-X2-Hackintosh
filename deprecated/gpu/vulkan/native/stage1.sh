#!/bin/zsh
# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
# Stage 1 of the native route, the part a Mac can check. The driver of
# stage0.sh runs against the kernel's own code for the interface, the window's
# page tables and the ring frame (kmd_host.cpp), three ways:
#   1. SurfaceNative, the test that runs on the Surface: its raw part must
#      pass, the CPU renderer must draw all eight scenes, and each of the four
#      GPU configurations must submit all of them;
#   2. every ring frame and command buffer of those runs must be well formed
#      and name only registers of this generation (pm4_check.py);
#   3. the Metal front end in use today, unchanged, over the same driver.
# No GPU takes part: on the Mac no scene of the GPU parts can match. That
# comparison is what the Surface is for.
#
#   drivers/gpu/native/stage1.sh [output directory]
set -eu
ROOT=${0:a:h:h:h:h}
HERE=$ROOT/drivers/gpu/native
OUT=$ROOT/build/surface-m7/native-route
RUN=${1:-$OUT/stage1}
FRONT=$ROOT/build/surface-m5/upstream-xnulinux/v2026.12.7/XnuCpuMetal.bundle
DRIVER=$OUT/build-tu/src/freedreno/vulkan/libvulkan_freedreno.dylib
[[ -f $DRIVER ]] || { echo 'run stage0.sh first'; exit 1; }
rm -rf $RUN
mkdir -p $RUN/cache
clang++ -std=c++17 -O1 -g -Wall -Wextra -Werror -dynamiclib $HERE/kmd_host.cpp -framework IOKit -framework CoreFoundation -o $RUN/libkmd_host.dylib
python3 -B $HERE/build_native.py $RUN --mesa $OUT/mesa --driver $DRIVER
APP=$RUN/SurfaceNative.app/Contents/MacOS/SurfaceNative
SURFACE_NATIVE_REPORT=$RUN/report.json SURFACE_NATIVE_CPU=$FRONT/Contents/Frameworks/libvulkan_lvp.dylib SURFACE_NATIVE_STEPS=$RUN/steps.log \
  KMD_PARTS=$RUN/parts.state KMD_CAPTURE=$RUN/app.rd DYLD_INSERT_LIBRARIES=$RUN/libkmd_host.dylib $APP --batch > $RUN/batch.out 2> $RUN/batch.err
python3 -B - $RUN/report.json <<'PY'
import json, sys
r = json.load(open(sys.argv[1]))
parts = {p["name"]: p for p in r["parts"]}
assert list(parts) == ["raw", "cpu", "gpu-direct", "gpu-tiled", "gpu-default", "metal-cpu", "metal-direct", "metal-direct-ubwc",
                       "metal-tiled", "metal-default", "metal-borrow-clean", "metal-borrow-snoop", "metal-borrow-default", "lent",
                       "layout", "ccu", "protect", "gpu-protected"], list(parts)
for name, p in parts.items():
    assert p["exit"] == 0 and not p["signal"] and not p["timeout"], (name, p["exit"], p["signal"], p["log"][-400:])
raw = [l for l in parts["raw"]["log"].splitlines() if l.startswith(("PASS", "FAIL", "STOP", "LEFT OUT"))]
assert len(raw) == 7 and all(l.startswith("PASS") for l in raw), raw
assert "\nRESULT parts=15 stages=7e\n" in parts["raw"]["log"] and not r["resets"] and not r["left_out"]
# The skipped stage is never asked for. Protection comes last, and is on for the last part.
assert "stage 7" not in parts["raw"]["log"]+parts["protect"]["log"] and "stage 8" not in parts["raw"]["log"]
assert "\nRESULT protect stages=300 frames=15\n" in parts["protect"]["log"] and parts["protect"]["log"].rstrip().endswith("PASS protect")
assert r["protected_stages"] == 0x300 and r["raw"] == "pass" and r["late_stages"] == 0xc00
# The two stages of rc9, each in a part of its own, after the comparisons. The
# driver is told this platform's layout: bank swizzle levels 2 and 3 off.
assert "\nRESULT layout stages=400 frames=15\n" in parts["layout"]["log"] and "\nRESULT ccu stages=800 frames=15\n" in parts["ccu"]["log"]
# Every step of the run is in the steps file, begun and ended, and the run is closed.
steps = [l.split() for l in open(r["steps"])]
begun = [l[2] for l in steps if l[0] == "B"]
assert all(l[1] == r["run"] and len(l) == 5 for l in steps) and steps[-1][:2] == ["F", r["run"]]
times = [int(l[4]) for l in steps]
assert times == sorted(times) and times[0] > 0
assert begun[:13] == ["part:raw", "connect-once", "connect", "probe", "query", "device", "alloc", "view", "memory",
                      "stage:1", "stage:2", "map", "frame:0"], begun[:13]
assert sorted(l[2] for l in steps if l[0] == "E") == sorted(begun) and all(l[3] == "0" for l in steps if l[0] == "E")
# rc14: 10 scenes in each Vulkan part, 58 in each Metal part (26 at two sizes and 6 at the panel's).
assert sum(b.startswith("scene:") for b in begun) == 5*10+8*58 and sum(b.startswith("late:") for b in begun) == 4*10+7*58
assert sum(b.startswith("time:") for b in begun) == 4*10+7*58
# rc14: every part that draws on the GPU says first how the driver may borrow pages.
assert sorted(b[7:] for b in begun if b.startswith("borrow:")) == sorted(n for n in parts if n.startswith(("gpu-", "metal-")) and n != "metal-cpu")
assert [b for b in begun if b.startswith("stage:")] == ["stage:%d" % i for i in (1, 2, 3, 4, 5, 6, 10, 11, 8, 9)]
for name, p in parts.items():
    if name not in ("raw", "protect", "layout", "ccu", "lent"):
        drawn = 58 if name.startswith("metal-") else 10
        assert p["log"].count("\nsaved scene ") == drawn and p["log"].rstrip().endswith("PASS scenes"), name
        assert "NOT DRAWN" not in p["log"] and "no pipeline" not in p["log"], name
        # Every GPU scene is read once more, in a submission of its own, and then timed.
        assert p["log"].count("\nkept read ") == p["log"].count("\ntime scene ") == (0 if name in ("cpu", "metal-cpu") else drawn), name
        # The Vulkan parts declare what their reads depend on; in the Metal parts that is the front end's business.
        assert ("\nsync 1\n" in p["log"]) == (not name.startswith("metal-")), name
        # The GPU parts run on the Adreno driver, also through the front end; the others on the CPU renderer.
        assert ('device "Adreno (TM) X2-85' in p["log"]) == (name not in ("cpu", "metal-cpu")), name
        assert ('device "llvmpipe' in p["log"]) == (name in ("cpu", "metal-cpu")), name
        assert ("\nfront end loaded\n" in p["log"]) == name.startswith("metal-"), name
# The stand-in draws nothing, and the comparison says so for every scene and both reads of it.
# What does match is the front end over the CPU against Vulkan over the same CPU, exactly.
assert r["scenes_total"] == 4*20+10+7*58*2 and r["scenes_passed"] == 10 and not r["not_drawn"]
# Every Metal scene has its name, and the panel-sized target has six of them.
named = {(c["width"], c["name"]) for c in r["scenes"] if c["part"] == "metal-direct"}
assert len(named) == 58 and {n for w, n in named if w == 2880} == {"blending", "draw-then-sample", "layers", "surface-target",
                                                                    "surface-source", "surface-redraw"}, sorted(named)
# rc14. The parts that borrow: the kernel offers it only to them, the driver takes it, and the pages are kept in
# step the way the part chose: cleaned around every submission, or mapped through the CPU's caches.
import re
host = {}
for line in open(sys.argv[1].replace("report.json", "batch.err"), errors="replace"):
    if line.startswith("KMD HOST"):
        fields = dict(f.split("=") for f in line.split()[2:])
        views, snooped = int(fields["views"]), int(fields["snooped"])
        host["none" if "import" not in fields else "clean" if views and not snooped else "snoop" if snooped and not views else "lent"] = fields
for name, p in parts.items():
    if p["borrow"] or (name.startswith(("gpu-", "metal-")) and name != "metal-cpu"):
        assert "\nborrow %d rc=0 query rc=0 flags=%d\n" % (p["borrow"], 1 if p["borrow"] else 0) in p["log"], name
    notes = p["front"]["counts"]
    if name.startswith("metal-") and name != "metal-cpu":
        # Without a GPU the front end's own check of pages drawn into in place cannot answer, so it keeps a copy
        # on the GPU's side of the borrowed pages; where nothing is borrowed it copies on the CPU, as until rc13.
        assert ("metal2vulkan-degrade-shadowed-texture" in notes) == bool(p["borrow"]), (name, sorted(notes))
        assert ("metal2vulkan-degrade-copied-host-pages" in notes) == (not p["borrow"]), (name, sorted(notes))
        assert p["front"]["first"] and all(len(l) <= 900 for l in p["front"]["first"])
    if name == "metal-cpu":
        assert p["log"].count(" other=0\n") == 3 and p["log"].count("\nfirst picture ") == 3, name
clean, snoop = host["clean"], host["snoop"]
assert int(clean["import"]) == int(clean["borrowed"]) == int(clean["views"]) > 0 and int(clean["syncs"]) > 0 and clean["snooped"] == "0", clean
assert int(snoop["import"]) == int(snoop["borrowed"]) == int(snoop["snooped"]) > 0 and snoop["views"] == snoop["syncs"] == "0", snoop
assert int(host["none"]["maps"]) > 0 and host["none"]["borrowed"] == "0"
assert (host["lent"]["import"], host["lent"]["views"], host["lent"]["snooped"], host["lent"]["lent"], host["lent"]["borrow"]) == ("3", "1", "1", "0", "0"), host["lent"]
# Borrowed pages word by word, without the driver: three ways of 64 rounds, each word right in both directions
# (a Mac has no cache between this stand-in and the program; on the Surface the third way is the one expected to fail).
assert r["lent"] == [{"way": w, "rounds": 64, "gpu-to-cpu-wrong": 0, "cpu-to-gpu-wrong": 0, "afterwards-wrong": 0} for w in (1, 2, 3)], r["lent"]
assert parts["lent"]["log"].rstrip().endswith("PASS lent") and "\nborrow 0 rc=0\n" in parts["lent"]["log"]
assert [b for b in begun if b.startswith("lent:")] == ["lent:connect", "lent:buffers"]+["lent:%s:%d" % (k, w) for w in (1, 2, 3)
                                                                                         for k in ("choose", "import", "map", "rounds", "free")]
assert {n for w, n in named if w == 256} >= {"surface-target", "surface-source", "surface-update", "texture-copy", "viewport-scissor",
                                             "depth-stencil", "multisample", "linear-filter", "bgra8-srgb", "rgba16f", "bgr10a2", "a8"}
assert [c["part"] for c in r["scenes"][:2]] == ["gpu-direct", "gpu-direct-late"]
front = [c for c in r["scenes"] if c["part"] == "metal-cpu"]
assert len(front) == 10 and all(c["pass"] and not c["different"] for c in front), front
assert all(c["different"] > c["pixels"]//2 and not c["pass"] for c in r["scenes"] if c["part"] != "metal-cpu")
print("PASS test program: raw part, 10 Vulkan scenes on the CPU and in 4 GPU configurations, 58 Metal scenes through the front end on the CPU (the 10 shared ones equal to Vulkan's) and in 7 GPU configurations, 3 of them over borrowed pages (%s borrowed and %s ranges cleaned in one; %s mapped through the caches in another), 892 comparisons that can fail" % (clean["borrowed"], clean["syncs"], snoop["snooped"]))
PY
grep -h '^KMD HOST' $RUN/batch.err | cut -c1-150
# rc14: the sum in exact arithmetic of the format scenes (srgb_check.py) is the CPU renderer's own picture for
# RGBA8, to the code; for the two sRGB formats that renderer is within three codes of it.
python3 -I -B $HERE/srgb_check.py "$(python3 -c 'import json,sys;print(json.load(open(sys.argv[1]))["directory"])' $RUN/report.json)" > $RUN/srgb.json
python3 -B - $RUN/srgb.json <<'PY'
import json, sys
rows = {(r["part"], r["scene"]): r for r in map(json.loads, open(sys.argv[1]))}
assert rows["metal-cpu", "rgba8"]["different"] == 0, rows["metal-cpu", "rgba8"]
for scene in ("bgra8-srgb", "rgba8-srgb"):
    assert 0 < rows["metal-cpu", scene]["largest"] <= 3, rows["metal-cpu", scene]
print("PASS exact arithmetic: RGBA8 equal to the CPU renderer's; sRGB within %d codes of it, %d pixels by two or more" %
      (rows["metal-cpu", "bgra8-srgb"]["largest"], rows["metal-cpu", "bgra8-srgb"]["two_or_more"]))
PY

# What a reset of the machine leaves, and what the next run makes of it. The
# stand-in kills the part and the program that started it inside a step, as the
# Surface did: once in an optional part of a frame, once in an optional
# register group. The run after them leaves both out and comes through.
mkdir $RUN/reset
again() {  # again NAME PARTS STEPS [VARIABLE=step]: one run against the steps file STEPS
  rm -f $RUN/reset/$3.parts
  env SURFACE_NATIVE_REPORT=$RUN/reset/$1.json SURFACE_NATIVE_CPU=$FRONT/Contents/Frameworks/libvulkan_lvp.dylib \
    SURFACE_NATIVE_STEPS=$RUN/reset/$3.log KMD_PARTS=$RUN/reset/$3.parts KMD_CAPTURE=$RUN/reset/$1.rd KMD_FLAG=$RUN/reset/$3.flag DYLD_INSERT_LIBRARIES=$RUN/libkmd_host.dylib ${4:-X=} ${5:-Y=} \
    $APP --batch "$2" > $RUN/reset/$1.out 2> $RUN/reset/$1.err
}
last() { tail -1 $RUN/reset/$1.log | cut -d' ' -f1,3; }
again one raw steps KMD_DIE=submit=7 && { echo 'the run survived its reset'; exit 1; }
[[ ! -e $RUN/reset/one.json && "$(last steps)" == 'B frame:+4' ]]
again two raw steps KMD_DIE=stage=5 && { echo 'the run survived its reset'; exit 1; }
[[ ! -e $RUN/reset/two.json && "$(last steps)" == 'B stage:5' ]]
# A part that only dies is not a reset: nothing is left out because of it.
again three raw steps KMD_ABORT=stage=6
again four raw steps
# A step that cannot be left out: the next run does not touch the kernel again.
again five raw must KMD_DIE=stage=2 && { echo 'the run survived its reset'; exit 1; }
again six raw must
# Protection that resets: the next run leaves it out, and draws nothing "under protection".
again seven 'raw protect gpu-protected' prot KMD_DIE=stage=9 && { echo 'the run survived its reset'; exit 1; }
[[ "$(last prot)" == 'B stage:9' ]]
again eight 'raw protect gpu-protected' prot
# A new stage that resets: the next run leaves it out and still takes the one after it. (rc20: stage 10 is in the kernel's
# default now; KMD_STAGES=7e is the service as this tool's own staged opening leaves it, where stage 10 is still to come.)
again eleven 'raw layout ccu' late KMD_DIE=stage=10 KMD_STAGES=7e && { echo 'the run survived its reset'; exit 1; }
[[ "$(last late)" == 'B stage:10' ]]
again twelve 'raw layout ccu' late KMD_STAGES=7e
# rc14. Borrowing a page that resets: the next run leaves that part out and takes the one after it.
again thirteen 'raw metal-borrow-clean metal-borrow-snoop' lend KMD_DIE=import=1 && { echo 'the run survived its reset'; exit 1; }
again fourteen 'raw metal-borrow-clean metal-borrow-snoop' lend
# A part that loses the GPU without a reset: the service closes, the parts after
# it do not try, and after the next start (no flag) the others get their turn.
again nine 'raw gpu-direct gpu-tiled' soft KMD_FAIL=map=10
[[ -e $RUN/reset/soft.flag ]] && rm $RUN/reset/soft.flag
again ten 'raw gpu-direct gpu-tiled' soft
python3 -B - $RUN/reset <<'PY'
import json, sys
from pathlib import Path
d = Path(sys.argv[1])
def run(name):
    r = json.load(open(d/(name+".json")))
    p = {x["name"]: x for x in r["parts"]}
    return r, p, [l for l in p["raw"]["log"].splitlines() if l.startswith(("PASS", "FAIL", "STOP", "LEFT OUT", "RESULT"))]
r, p, lines = run("three")
# The program's own handler turns the abort into exit code 128+6, after a backtrace in the part's log.
assert sorted(r["resets"]) == ["frame:+4", "stage:5"] and p["raw"]["exit"] == 134 and "SIGNAL 6" in p["raw"]["log"], (r["resets"], p["raw"]["exit"])
r, p, lines = run("four")
assert sorted(r["resets"]) == ["frame:+4", "stage:5"] and p["raw"]["exit"] == 0, (r["resets"], p["raw"]["exit"], lines)
assert sum(l.startswith("LEFT OUT") for l in lines) == 2 and "RESULT parts=11 stages=5e" in lines and lines[-1] == "PASS raw", lines
assert "> stage:5" not in p["raw"]["log"] and "> frame:+4" not in p["raw"]["log"] and "> stage:6" in p["raw"]["log"] and "> frame:+8" in p["raw"]["log"]
r, p, lines = run("six")
assert r["resets"] == ["stage:2"] and p["raw"]["exit"] == 3 and len(lines) == 1 and lines[0].startswith("STOP stage:2 "), (r["resets"], lines)
assert "> " not in p["raw"]["log"] and not list(d.glob("six.rd*")) and r["raw"] == "stop"
r, p, lines = run("eight")
assert r["resets"] == ["stage:9"] and p["protect"]["exit"] == 0 and "RESULT protect stages=100 frames=15" in p["protect"]["log"], (r["resets"], p["protect"]["log"][-300:])
assert "gpu-protected" not in p and r["left_out"] == [{"name": "gpu-protected", "why": "unprotected"}], r["left_out"]
r, p, lines = run("nine")
assert not r["resets"] and p["raw"]["exit"] == 0 and p["gpu-direct"]["exit"] not in (0, 3, 5) and p["gpu-tiled"]["exit"] == 5, [(k, v["exit"]) for k, v in p.items()]
assert "STOP the GPU service is closed" in p["gpu-tiled"]["log"] and not r["left_out"]
r, p, lines = run("ten")
assert p["raw"]["exit"] == 0 and "gpu-direct" not in p and p["gpu-tiled"]["exit"] == 0 and r["left_out"] == [{"name": "gpu-direct", "why": "failed"}], r["left_out"]
r, p, lines = run("twelve")
assert r["resets"] == ["stage:10"] and p["layout"]["exit"] == 0 and "RESULT layout stages=0" in p["layout"]["log"], (r["resets"], p["layout"]["log"][-200:])
assert "LEFT OUT stage 10" in p["layout"]["log"] and "RESULT ccu stages=800" in p["ccu"]["log"] and r["late_stages"] == 0x800
r, p, lines = run("fourteen")
assert len(r["resets"]) == 1 and r["resets"][0].split(":")[1] == "metal-borrow-clean", r["resets"]
assert "metal-borrow-clean" not in p or p["metal-borrow-clean"]["exit"] in (0, 3), r["left_out"]
assert p["metal-borrow-snoop"]["exit"] == 0 and p["metal-borrow-snoop"]["log"].rstrip().endswith("PASS scenes")
print("PASS a reset while a page is borrowed: %s; the next run goes past it (%s) and the part after it runs whole" %
      (r["resets"][0], r["left_out"] or "the step is left out"))
print("PASS resets and failures: optional steps left out, a part that only died is not a reset, a needed step stops the next run,")
print("     protection that resets is left out, a part that lost the GPU gives way to the others after the next start")
PY
n=0
for capture in $RUN/app.rd.*; do
  python3 -B $HERE/pm4_check.py $capture --mesa $OUT/mesa > $capture.check || { tail -8 $capture.check; exit 1; }
  n=$((n+1))
done
[[ $n == 16 ]]
echo "PASS $n captures: $(cat $RUN/app.rd.*.check | grep -c '^PASS') checked, $(cat $RUN/app.rd.*.check | awk '/packets,/ {p+=$1; w+=$3} END {print p" packets, "w" register writes"}')"
# rc11: where the test declares that its copy depends on the drawing, the driver
# waits for idle between writing the colour cache back and the copy; where the
# test does not declare it, the driver does not wait. That was rc8 to rc10.
python3 -B - $RUN/report.json $HERE $OUT/mesa <<'PY'
import json, subprocess, sys
r = json.load(open(sys.argv[1]))
counts = []
for p in r["parts"]:
    if not p["name"].startswith(("gpu", "metal-")) or p["name"] == "metal-cpu":   # (not "lent": it draws nothing)
        continue
    capture = sys.argv[1].replace("report.json", "app.rd.") + p["log"].split("\n")[0].split()[3]
    out = subprocess.run([sys.executable, "-B", sys.argv[2]+"/sync_check.py", capture, "--mesa", sys.argv[3]],
                         capture_output=True, text=True, check=True).stdout.split()
    waited, unwaited = int(out[1]), int(out[3])
    assert unwaited == 0 and waited >= 91, (p["name"], waited, unwaited)
    counts.append("%s %d" % (p["name"], waited))
print("PASS the driver waits before every copy after a write-back, in every part (%s): the test declares the dependency, and so does the Metal front end" % ", ".join(counts))
PY
# The same frames are not valid for the generation before: the check can fail.
last=$(ls -tr $RUN/app.rd.* | grep -v check | tail -1)     # by time: process numbers start again
python3 -B $HERE/pm4_check.py $last --mesa $OUT/mesa --chip A7XX > $RUN/a7xx.check && { echo 'the A7XX check passed'; exit 1; }
echo "as A7XX: $(grep -c '^UNKNOWN' $RUN/a7xx.check) unknown registers, refused"

# The Metal front end, with a cache of its own: an earlier run decides
# nothing here.
print -r -- "{\"ICD\": {\"api_version\": \"1.4.363\", \"library_arch\": \"64\", \"library_path\": \"$DRIVER\"}, \"file_format_version\": \"1.0.1\"}" > $RUN/freedreno_icd.json
clang++ -std=c++20 -fobjc-arc -arch arm64 -g -mmacosx-version-min=27.0 $HERE/metal_scene.mm -framework Foundation -framework Metal -o $RUN/metal_scene
XNU_CPU_METAL_CACHE_DIR=$RUN/cache $RUN/metal_scene $FRONT XnuCpuMetalDevice > $RUN/metal-cpu.log 2>&1 || { grep -v '^metal2vulkan:' $RUN/metal-cpu.log | tail -5; exit 1; }
echo "front end on the CPU renderer: $(grep '^PASS' $RUN/metal-cpu.log)"
XNU_CPU_METAL_CACHE_DIR=$RUN/cache XNU_CPU_METAL_ICD=$RUN/freedreno_icd.json TU_DARWIN_SERVICE=IOAccelerator KMD_CAPTURE=$RUN/metal.rd \
  DYLD_INSERT_LIBRARIES=$RUN/libkmd_host.dylib $RUN/metal_scene $FRONT XnuCpuMetalDevice > $RUN/metal-gpu.log 2>&1 || { grep -v '^metal2vulkan:' $RUN/metal-gpu.log | tail -30; exit 1; }
grep -E '^device|^PASS' $RUN/metal-gpu.log
grep '^KMD HOST' $RUN/metal-gpu.log | cut -c1-150
python3 -B $HERE/pm4_check.py $RUN/metal.rd.* --mesa $OUT/mesa > $RUN/metal.check || { tail -8 $RUN/metal.check; exit 1; }
sed -n '1,2p;$p' $RUN/metal.check
echo 'PASS stage 1 on the host'

#!/bin/zsh
# SPDX-License-Identifier: MIT
# rc15, on the Mac: the plug-in of the native route (build_route.py), loaded as
# WindowServer loads it. The test tool's Metal scenes run through it in a
# process named WindowServer and in one of another name, against the kernel's
# own code for the interface (kmd_host.cpp), as in stage1.sh.
#   1. WindowServer, the kernel admits it: the Adreno driver, pages borrowed
#      the way the boot chose, every command valid;
#   2. rc23, another process, which the kernel gives a place beside WindowServer:
#      the Adreno driver, in its own part of the address space, every command
#      valid; one that gets no place, one that asks for the CPU and one after
#      the GPU service has closed: the CPU renderer, and the pictures of the CPU
#      plug-in itself, byte for byte;
#   3. WindowServer, the GPU service closed: the CPU renderer, the same pictures;
#   4. rc16, WindowServer before the GPU service is up, as on the Surface: it
#      waits and takes the Adreno driver; where the service never comes up it
#      waits its twenty seconds and draws on the CPU renderer.
#   5. rc24, windows opened and closed quickly, with a GPU that takes a
#      millisecond for each submission: nothing that a submission reads is
#      changed, unmapped or used again before it ends. The control, where the
#      client is told of two submissions too early, must be found out.
# No GPU takes part, and arm64e cannot run here: only the arm64 half is run.
#
#   drivers/gpu/native/route.sh [output directory]      (after stage0.sh and stage1.sh)
set -eu
ROOT=${0:a:h:h:h:h}
HERE=$ROOT/drivers/gpu/native
OUT=$ROOT/build/surface-m7/native-route
RUN=${1:-$OUT/route}
VERSION=$(python3 -B $ROOT/platform/version.py version)
NAME=$(python3 -B $ROOT/platform/version.py native)
CPU=$ROOT/build/surface-m5/upstream-xnulinux/v2026.12.7/XnuCpuMetal.bundle
ONE=$OUT/stage1
[[ -f $OUT/both/libvulkan_freedreno.dylib && -x $ONE/SurfaceNative.app/Contents/MacOS/SurfaceNative ]] || { echo 'run stage0.sh and stage1.sh first'; exit 1; }
rm -rf $RUN
mkdir -p $RUN/GPUBundles $RUN/logs $RUN/said
# As in /Library/GPUBundles: the two bundles side by side.
ln -s $CPU $RUN/GPUBundles/XnuCpuMetal.bundle
python3 -B $HERE/build_route.py $ROOT/refs/AFK-surf_xnulinux $CPU $OUT/both/libvulkan_freedreno.dylib $RUN/GPUBundles/$NAME.bundle > $RUN/build.log 2>&1 || { tail -5 $RUN/build.log; exit 1; }
PLUG=$RUN/GPUBundles/$NAME.bundle
[[ "$(lipo -archs $PLUG/Contents/MacOS/$NAME)" == 'arm64 arm64e' && "$(lipo -archs $PLUG/Contents/Frameworks/libvulkan_freedreno.dylib)" == 'arm64 arm64e' ]]
# The arm64 half of the driver in the bundle is the driver every other host check runs, but for its debugging symbols.
lipo -thin arm64 $PLUG/Contents/Frameworks/libvulkan_freedreno.dylib -output $RUN/arm64.thin
cp $OUT/build-tu/src/freedreno/vulkan/libvulkan_freedreno.dylib $RUN/arm64.plain
# (Both go the same way: symbols off, signed, signature off again. Signing sets the size of the last segment.)
strip -S $RUN/arm64.plain 2> /dev/null
codesign -f -s - --timestamp=none $RUN/arm64.plain 2> /dev/null
codesign --remove-signature $RUN/arm64.thin
codesign --remove-signature $RUN/arm64.plain
cmp $RUN/arm64.thin $RUN/arm64.plain
clang++ -std=c++17 -O1 -g -Wall -Wextra -Werror -dynamiclib $HERE/kmd_host.cpp -framework IOKit -framework CoreFoundation -o $RUN/libkmd_host.dylib
# The test tool under two names. What the plug-in decides goes by the process's name.
ln -s $ONE/SurfaceNative.app/Contents/MacOS/SurfaceNative $RUN/WindowServer
ln -s $ONE/SurfaceNative.app/Contents/MacOS/SurfaceNative $RUN/Dock
go() {  # go NAME PROGRAM [VARIABLE=value ...]: the Metal scenes through the plug-in, in a process called PROGRAM
  local name=$1 program=$2; shift 2
  mkdir -p $RUN/$name $RUN/logs/$name
  env SURFACE_NATIVE_LOGDIR=$RUN/logs/$name SURFACE_NATIVE_STEPS=$RUN/$name.steps SURFACE_NATIVE_RUN=$name SURFACE_NATIVE_SYNC=1 \
    SURFACE_NATIVE_FRONT=$PLUG SURFACE_NATIVE_CLASS=${NAME}Device XNU_CPU_METAL_CACHE_DIR=$RUN/$name/cache MESA_SHADER_CACHE_DISABLE=true \
    KMD_PARTS=$RUN/$name.parts KMD_CAPTURE=$RUN/$name.rd DYLD_INSERT_LIBRARIES=$RUN/libkmd_host.dylib "$@" \
    $RUN/$program --part metal-cpu $RUN/$name $CPU/Contents/Frameworks/libvulkan_lvp.dylib $PLUG/Contents/Frameworks/libvulkan_freedreno.dylib \
    > $RUN/$name.out 2> $RUN/$name.err &
  local pid=$!
  wait $pid || { echo "$name failed"; tail -5 $RUN/logs/$name/metal-cpu.log; exit 1; }
  mv $RUN/logs/$name/metal-cpu.log $RUN/$name.log
  # Only three captures are looked at below, and each is more than a gigabyte.
  if [[ $name != desktop && $name != app && $name != last ]]; then rm -f $RUN/$name.rd.*(N); fi
  # What a process called WindowServer said went to its file in /private/var/tmp.
  if [[ -f /private/var/tmp/SurfaceNative-$VERSION-$pid.log ]]; then mv /private/var/tmp/SurfaceNative-$VERSION-$pid.log $RUN/said/$name.log; fi
}
# 5. Beside the others; no capture is written (KMD_WATCH).
mkdir -p $RUN/windows
clang++ -std=c++17 -O1 -fobjc-arc -Wall -Wextra -Werror $HERE/window_stress.mm -framework Foundation -framework Metal -framework IOSurface -o $RUN/windows/WindowServer
xcrun -sdk macosx metal -c -mmacosx-version-min=27.0 $HERE/shaders/scenes.metal -o $RUN/windows/scenes.air
xcrun -sdk macosx metallib $RUN/windows/scenes.air -o $RUN/windows/scenes.metallib
windows() {  # windows NAME [VARIABLE=value ...]
  local name=$1; shift
  env KMD_DESKTOP=2 KMD_WATCH=1 KMD_GPU_US=1000 KMD_PARTS=$RUN/windows/$name.parts XNU_CPU_METAL_CACHE_DIR=$RUN/windows/$name.cache MESA_SHADER_CACHE_DISABLE=true \
    DYLD_INSERT_LIBRARIES=$RUN/libkmd_host.dylib "$@" $RUN/windows/WindowServer $PLUG ${NAME}Device $RUN/windows/scenes.metallib 120 \
    > $RUN/windows/$name.out 2> $RUN/windows/$name.err &
  local pid=$!
  wait $pid || { echo "windows $name failed"; tail -3 $RUN/windows/$name.out $RUN/windows/$name.err; exit 1; }
  mv /private/var/tmp/SurfaceNative-$VERSION-$pid.log $RUN/said/windows-$name.log
}
(windows right) > $RUN/windows/right.go 2>&1 &
RIGHT=$!
(windows early KMD_EARLY=2) > $RUN/windows/early.go 2>&1 &
EARLY=$!
# At once, three at a time: none depends on another, and each has files of its own.
: > $RUN/closed.flag
APPS=/private/var/tmp/SurfaceNative-$VERSION-apps.log
rm -f $APPS
typeset -a RUNS
RUNS=(
  "desktop WindowServer KMD_DESKTOP=2 SURFACE_ROUTE_TALLY_MB=4"
  "app Dock KMD_DESKTOP=2 KMD_APP=1"
  "last Dock KMD_DESKTOP=2 KMD_APP=24 KMD_GPU_US=3000"
  "other Dock KMD_REFUSE=1"
  "asked Dock KMD_DESKTOP=2 KMD_APP=2 SURFACE_ROUTE_CPU=1"
  "gone Dock KMD_DESKTOP=2 KMD_APP=2 KMD_FLAG=${(q)RUN}/closed.flag"
  "closed WindowServer KMD_DESKTOP=2 KMD_FLAG=${(q)RUN}/closed.flag SURFACE_ROUTE_CHECK=1"
  "late WindowServer KMD_DESKTOP=2 KMD_COLD_MS=2500"
  # The plug-in's waits at a hundredth of their length (SurfaceRoute.h), so that none of this waits for real.
  "never WindowServer KMD_DESKTOP=2 KMD_COLD_MS=600000 SURFACE_ROUTE_TICK_US=1000"
  # rc18: a GPU that takes longer than twenty seconds to power up, and says so; and one that says so and never opens.
  "slow WindowServer KMD_DESKTOP=2 KMD_COLD_MS=400 KMD_START_MS=20 SURFACE_ROUTE_TICK_US=1000"
  "stuck WindowServer KMD_DESKTOP=2 KMD_COLD_MS=600000 KMD_START_MS=20 SURFACE_ROUTE_TICK_US=1000")
typeset -A JOB
for line in $RUNS; do
  words=(${(Q)${(z)line}})
  while (( ${#${(f)"$(jobs -r)"}} >= 3 )); do sleep 0.1; done
  (go $words) > $RUN/$words[1].go 2>&1 &
  last=$!
  which=$words[1]
  JOB[$which]=$last
  # WindowServer comes first and makes the file that applications write their line to.
  if [[ $which == desktop ]]; then for i in {1..100}; do [[ -f $APPS ]] && break; sleep 0.1; done; fi
done
bad=0
for name in ${(k)JOB}; do wait $JOB[$name] || { cat $RUN/$name.go; bad=1; }; done
wait $RIGHT || { cat $RUN/windows/right.go; bad=1; }
wait $EARLY || { cat $RUN/windows/early.go; bad=1; }
(( bad )) && exit 1
python3 -B - $RUN <<'PY'
import re, sys
from pathlib import Path
run = Path(sys.argv[1])
def watched(name):
    line, = [l for l in (run/"said"/("windows-%s.log" % name)).read_text(errors="replace").splitlines() if l.startswith("KMD WATCHED")]
    assert line.startswith("KMD WATCHED odd=0 "), line
    return [tuple(map(int, m)) for m in re.findall(r"(\d+) changed (\d+) gone (\d+)", line)]
right, early = watched("right"), watched("early")
assert sum(n > 0 for n, _, _ in right) >= 5 and not any(c or g for _, c, g in right), right
assert sum(c+g for _, c, g in early) > 100, early
print("PASS windows opened and closed: %d pieces read by submissions, none changed or gone before their end; told two too early, %d are" %
      (sum(n for n, _, _ in right), sum(c+g for _, c, g in early)))
PY
mv $APPS $RUN/said/apps.txt
python3 -B - $RUN $ONE <<'PY'
import json, sys
from pathlib import Path
run, one = Path(sys.argv[1]), Path(sys.argv[2])
log = {n: (run/(n+".log")).read_text() for n in ("desktop", "app", "last", "other", "asked", "gone", "closed", "late", "never", "slow", "stuck")}
said = {n: (run/"said"/(n+".log")).read_text(errors="replace") if (run/"said"/(n+".log")).exists() else None for n in log}
# 1. WindowServer on the route: admitted, the Adreno driver, its device open, 58 scenes drawn.
assert said["desktop"] and "SurfaceNative route: admitted, status 0 faults 0\n" in said["desktop"], said["desktop"]
assert "opens the Adreno driver\n" in said["desktop"] and "SurfaceNative route: the Adreno device is open\n" in said["desktop"]
# rc19: what the process holds in textures is written as it grows, by where Metal keeps it.
import re
grown = re.findall(r"SurfaceNative route: textures \(grown\): shared (\d+) of (\d+), (\d+) MiB; private (\d+) of (\d+), (\d+) MiB; "
                   r"memoryless (\d+) of (\d+), (\d+) MiB; over other memory (\d+) of (\d+), (\d+) MiB; over a surface (\d+) of (\d+), (\d+) MiB;\n",
                   said["desktop"])
assert grown and all(int(g[0]) <= int(g[1]) for g in grown) and any(int(g[2])+int(g[5])+int(g[8]) >= 4 for g in grown), said["desktop"][:600]
print("PASS textures held: %d lines, the last %s" % (len(grown), " ".join(grown[-1])))
assert 'device "Adreno (TM) X2-85' in log["desktop"] and log["desktop"].count("\nsaved scene ") == 58 and log["desktop"].rstrip().endswith("PASS scenes")
host = [l for l in (run/"desktop.err").read_text(errors="replace").splitlines() if l.startswith("KMD HOST")]
assert not host, "the plug-in's process keeps its standard error in its own file"
host = [l for l in said["desktop"].splitlines() if l.startswith("KMD HOST")]
assert len(host) == 1, host
f = dict(x.split("=") for x in host[0].split()[2:])
# Two connections: the plug-in's question and the driver's own. Pages borrowed through the caches, as the boot chose; none cleaned.
assert f["opens"] == "3" and f["refused"] == "0" and int(f["submit"]) > 350 and int(f["import"]) > 0, f
assert f["borrow"] == "2" and int(f["snooped"]) == int(f["borrowed"]) == int(f["import"]) and f["syncs"] == "0", f
# The front end's notes are in the file too: it borrowed the IOSurface's pages and did not copy them on the CPU.
assert "metal2vulkan-degrade-copied-host-pages" not in said["desktop"] and "[metal2vulkan-" in said["desktop"]
# rc20: the driver chooses how it renders (no TU_DEBUG of the plug-in's), and the device is asked once whether the GPU
# reads what the CPU wrote into a tiled texture. No GPU reads anything here, so the answer is "wrong" for each of the four;
# on the CPU renderer (3, asked for the check) each is exact, which is what the check must say of a device that is right.
checked = re.findall(r"SurfaceNative route: written on the CPU, read by the GPU: (\w+) (\d+)x\d+ (exact|wrong in (\d+) of (\d+) texels)", said["desktop"])
assert [c[:2] for c in checked] == [("RGBA8", "256"), ("RGBA8", "1024"), ("R8", "1024"), ("RGBA16Float", "512")], said["desktop"][:900]
assert all(c[2] != "exact" and 2*int(c[3]) > int(c[4]) for c in checked), checked
checked = re.findall(r"SurfaceNative route: written on the CPU, read by the GPU: (\w+) (\d+)x\d+ (exact|wrong)", said["closed"])
assert [c[2] for c in checked] == ["exact"]*4, said["closed"][:900]
assert all("written on the CPU" not in (said[n] or "") for n in ("other", "never", "stuck"))
print("PASS written on the CPU, read by the GPU: asked of the Adreno device (no GPU here: %s) and exact on the CPU renderer" % ", ".join(c[2].split(",")[0] for c in re.findall(r"read by the GPU: (\w+) (\d+)x\d+ (wrong in \d+ of \d+)", said["desktop"])))
# 2. Another process with a place beside WindowServer: the Adreno driver, in the part of that place. Its standard error is
# its own (the stand-in's line is there), and one line says in a file of WindowServer's what it got.
for name, place in (("app", 1), ("last", 24)):
    assert said[name] is None and 'device "Adreno (TM) X2-85' in log[name] and log[name].count("\nsaved scene ") == 58 and log[name].rstrip().endswith("PASS scenes"), name
    err = (run/(name+".err")).read_text(errors="replace")
    host = [dict(x.split("=") for x in l.split()[2:]) for l in err.splitlines() if l.startswith("KMD HOST")]
    assert len(host) == 1 and "SurfaceNative route" not in err, (name, err[-400:])
    h = host[0]
    # It left with everything: no buffer lost, and what was still mapped went at once.
    assert h["place"] == str(place) and h["refused"] == h["lost"] == h["live"] == h["ownmib"] == h["apprefused"] == "0" and h["left"] == h["pages"].replace("0", "1") == "1", (name, h)
    # (How many submissions there are depends on how fast the GPU is; what they draw does not, and is counted below.)
    assert h["opens"] == "3" and int(h["submit"]) > 100 and int(h["import"]) > 0 and h["borrow"] == "2" and int(h["maps"]) == int(h["unmaps"]), (name, h)
    assert int(h["flying"]) <= 2 and (name == "app" or int(h["turns"]) > 0), (name, h)
print("PASS an application beside WindowServer: 58 scenes in the first and in the last place, %s submissions, at most %s in the ring, %s waited for their turn, nothing left behind" % (h["submit"], h["flying"], h["turns"]))
told = sorted(l.split("] ")[1] for l in (run/"said"/"apps.txt").read_text().splitlines() if l.startswith("Dock["))
assert told == sorted(["GPU", "GPU", "CPU: asked for", "CPU: no place, or no GPU service", "CPU: no place, or no GPU service"]), told
# 3. WindowServer where the GPU service has closed: it asks, is told of the fault, and draws on the CPU renderer.
for name in ("other", "asked", "gone"):
    assert said[name] is None and "SurfaceNative route" not in (run/(name+".err")).read_text(errors="replace"), name
assert said["closed"] and "admitted, status 0 faults 1\n" in said["closed"] and "draws on the CPU renderer\n" in said["closed"]
assert "opens the Adreno driver" not in said["closed"]
# The service was up at once in 1, and had failed at once in 3: neither waits.
assert "the GPU service answered 0 after 0.0 s\n" in said["desktop"] and "the GPU service answered e00002ca after 0.0 s\n" in said["closed"]
# 4. Asked 2.5 s too early, WindowServer waits and then draws on the GPU like the first one.
import re
waited = re.search(r"the GPU service answered 0 after (\d+)\.(\d) s\n", said["late"])
assert waited and 20 <= int(waited[1])*10+int(waited[2]) <= 40, said["late"][:400]
assert "opens the Adreno driver\n" in said["late"] and "the Adreno device is open\n" in said["late"]
assert 'device "Adreno (TM) X2-85' in log["late"] and log["late"].count("\nsaved scene ") == 58 and log["late"].rstrip().endswith("PASS scenes")
asks = [dict(x.split("=") for x in l.split()[2:])["asks"] for l in said["late"].splitlines() if l.startswith("KMD HOST")]
assert len(asks) == 1 and 20 <= int(asks[0]) <= 42, asks
# A service that never comes up: twenty seconds, then the CPU renderer.
assert "the GPU service answered e00002d8 after 20.0 s\n" in said["never"] and "draws on the CPU renderer\n" in said["never"]
assert "opens the Adreno driver" not in said["never"]
# rc18. A GPU that is powering up is waited for beyond the twenty seconds; one that never opens costs a minute.
waited = re.search(r"the GPU service answered 0 after (\d+)\.(\d) s\n", said["slow"])
assert waited and 201 <= int(waited[1])*10+int(waited[2]) <= 599, said["slow"][:400]
assert "opens the Adreno driver\n" in said["slow"] and "the Adreno device is open\n" in said["slow"]
assert 'device "Adreno (TM) X2-85' in log["slow"] and log["slow"].count("\nsaved scene ") == 58 and log["slow"].rstrip().endswith("PASS scenes")
assert "the GPU service answered e00002d5 after 60.0 s\n" in said["stuck"] and "draws on the CPU renderer\n" in said["stuck"]
assert "opens the Adreno driver" not in said["stuck"]
reference = json.load(open(one/"report.json"))["directory"]
for name in ("other", "asked", "gone", "closed", "never", "stuck"):
    assert 'device "llvmpipe' in log[name] and log[name].count("\nsaved scene ") == 58 and log[name].rstrip().endswith("PASS scenes"), name
    same = 0
    for picture in sorted((run/name).glob("metal-cpu-0-*.raw")):
        assert picture.read_bytes() == (Path(reference)/picture.name).read_bytes(), (name, picture.name)
        same += 1
    assert same == 26, (name, same)
print("PASS the plug-in of the native route: WindowServer takes the Adreno driver (%s submissions, %s buffers borrowed through the caches)," % (f["submit"], f["borrowed"]))
print("     a process without a place, one that asked for the CPU and all without the GPU service draw on the CPU renderer, 26 pictures each equal to the CPU plug-in's;")
print("     asked %s.%s s before the service was up, WindowServer waited and took the Adreno driver; without a service it gave up after 20 s" % (waited[1], waited[2]))
PY
JOB=()
for capture in $RUN/desktop.rd.* $RUN/app.rd.* $RUN/last.rd.*; do
  python3 -B $HERE/pm4_check.py $capture --mesa $OUT/mesa > $capture.check &
  last=$!
  JOB[$capture]=$last
done
(( ${#JOB} == 3 ))
for capture in ${(k)JOB}; do
  wait $JOB[$capture] || { tail -8 $capture.check; exit 1; }
  # rc22: how many submissions there are depends on how long the stand-in's GPU takes (KMD_GPU_US: 575 at once, 403 at
  # 1.5 ms, none of the missing ones draws), what they draw does not.
  grep -q 'CP_DRAW_INDX_OFFSET=1226[, ]' $capture.check || { grep '^opcodes' $capture.check; exit 1; }
done
echo "PASS the commands of the three processes: $(cat $RUN/{desktop,app,last}.rd.*.check | grep -c '^PASS') captures checked, $(awk '/packets,/ {print $1" packets"}' $RUN/desktop.rd.*.check)"
echo 'PASS the native route plug-in on the host'

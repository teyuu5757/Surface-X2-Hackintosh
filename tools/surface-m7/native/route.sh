#!/bin/zsh
# SPDX-License-Identifier: MIT
# rc15, on the Mac: the plug-in of the native route (build_route.py), loaded as
# WindowServer loads it. The test tool's Metal scenes run through it in a
# process named WindowServer and in one of another name, against the kernel's
# own code for the interface (kmd_host.cpp), as in stage1.sh.
#   1. WindowServer, the kernel admits it: the Adreno driver, pages borrowed
#      the way the boot chose, every command valid;
#   2. another process: the CPU renderer, and the pictures of the CPU plug-in
#      itself, byte for byte;
#   3. WindowServer, the GPU service closed: the CPU renderer, the same pictures;
#   4. rc16, WindowServer before the GPU service is up, as on the Surface: it
#      waits and takes the Adreno driver; where the service never comes up it
#      waits its twenty seconds and draws on the CPU renderer.
# No GPU takes part, and arm64e cannot run here: only the arm64 half is run.
#
#   tools/surface-m7/native/route.sh [output directory]      (after stage0.sh and stage1.sh)
set -eu
ROOT=${0:a:h:h:h:h}
HERE=$ROOT/tools/surface-m7/native
OUT=$ROOT/build/surface-m7/native-route
RUN=${1:-$OUT/route}
CPU=$ROOT/build/surface-m5/upstream-xnulinux/v2026.12.7/XnuCpuMetal.bundle
ONE=$OUT/stage1
[[ -f $OUT/both/libvulkan_freedreno.dylib && -x $ONE/SurfaceNative.app/Contents/MacOS/SurfaceNative ]] || { echo 'run stage0.sh and stage1.sh first'; exit 1; }
rm -rf $RUN
mkdir -p $RUN/GPUBundles $RUN/logs $RUN/said
# As in /Library/GPUBundles: the two bundles side by side.
ln -s $CPU $RUN/GPUBundles/XnuCpuMetal.bundle
python3 -B $HERE/build_route.py $ROOT/refs/AFK-surf_xnulinux $CPU $OUT/both/libvulkan_freedreno.dylib $RUN/GPUBundles/SurfaceNativeRC21.bundle > $RUN/build.log 2>&1 || { tail -5 $RUN/build.log; exit 1; }
PLUG=$RUN/GPUBundles/SurfaceNativeRC21.bundle
[[ "$(lipo -archs $PLUG/Contents/MacOS/SurfaceNativeRC21)" == 'arm64 arm64e' && "$(lipo -archs $PLUG/Contents/Frameworks/libvulkan_freedreno.dylib)" == 'arm64 arm64e' ]]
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
  mkdir -p $RUN/$name
  env SURFACE_NATIVE_LOGDIR=$RUN/logs SURFACE_NATIVE_STEPS=$RUN/$name.steps SURFACE_NATIVE_RUN=$name SURFACE_NATIVE_SYNC=1 \
    SURFACE_NATIVE_FRONT=$PLUG SURFACE_NATIVE_CLASS=SurfaceNativeRC21Device XNU_CPU_METAL_CACHE_DIR=$RUN/$name/cache MESA_SHADER_CACHE_DISABLE=true \
    KMD_PARTS=$RUN/$name.parts KMD_CAPTURE=$RUN/$name.rd DYLD_INSERT_LIBRARIES=$RUN/libkmd_host.dylib "$@" \
    $RUN/$program --part metal-cpu $RUN/$name $CPU/Contents/Frameworks/libvulkan_lvp.dylib $PLUG/Contents/Frameworks/libvulkan_freedreno.dylib \
    > $RUN/$name.out 2> $RUN/$name.err &
  local pid=$!
  wait $pid || { echo "$name failed"; tail -5 $RUN/logs/metal-cpu.log; exit 1; }
  mv $RUN/logs/metal-cpu.log $RUN/$name.log
  # What a process called WindowServer said went to its file in /private/var/tmp.
  if [[ -f /private/var/tmp/SurfaceNativeRC21-$pid.log ]]; then mv /private/var/tmp/SurfaceNativeRC21-$pid.log $RUN/said/$name.log; fi
}
go desktop WindowServer KMD_DESKTOP=2 SURFACE_ROUTE_TALLY_MB=4
go other Dock
: > $RUN/closed.flag
go closed WindowServer KMD_DESKTOP=2 KMD_FLAG=$RUN/closed.flag SURFACE_ROUTE_CHECK=1
go late WindowServer KMD_DESKTOP=2 KMD_COLD_MS=2500
# The plug-in's waits at a hundredth of their length (SurfaceRoute.h), so that none of this waits for real.
go never WindowServer KMD_DESKTOP=2 KMD_COLD_MS=600000 SURFACE_ROUTE_TICK_US=1000
# rc18: a GPU that takes longer than twenty seconds to power up, and says so; and one that says so and never opens.
go slow WindowServer KMD_DESKTOP=2 KMD_COLD_MS=400 KMD_START_MS=20 SURFACE_ROUTE_TICK_US=1000
go stuck WindowServer KMD_DESKTOP=2 KMD_COLD_MS=600000 KMD_START_MS=20 SURFACE_ROUTE_TICK_US=1000
python3 -B - $RUN $ONE <<'PY'
import json, sys
from pathlib import Path
run, one = Path(sys.argv[1]), Path(sys.argv[2])
log = {n: (run/(n+".log")).read_text() for n in ("desktop", "other", "closed", "late", "never", "slow", "stuck")}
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
assert f["opens"] == "3" and f["refused"] == "0" and int(f["submit"]) > 500 and int(f["import"]) > 0, f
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
# 2. Any other process: no question to the kernel, the CPU renderer, and the CPU plug-in's own pictures.
# 3. WindowServer where the GPU service has closed: it asks, is told of the fault, and draws on the CPU renderer.
assert said["other"] is None and "KMD HOST" not in (run/"other.err").read_text(errors="replace")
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
for name in ("other", "closed", "never", "stuck"):
    assert 'device "llvmpipe' in log[name] and log[name].count("\nsaved scene ") == 58 and log[name].rstrip().endswith("PASS scenes"), name
    same = 0
    for picture in sorted((run/name).glob("metal-cpu-0-*.raw")):
        assert picture.read_bytes() == (Path(reference)/picture.name).read_bytes(), (name, picture.name)
        same += 1
    assert same == 26, (name, same)
print("PASS the plug-in of the native route: WindowServer takes the Adreno driver (%s submissions, %s buffers borrowed through the caches)," % (f["submit"], f["borrowed"]))
print("     another process and WindowServer without the GPU service draw on the CPU renderer, 26 pictures each equal to the CPU plug-in's;")
print("     asked %s.%s s before the service was up, WindowServer waited and took the Adreno driver; without a service it gave up after 20 s" % (waited[1], waited[2]))
PY
n=0
for capture in $RUN/desktop.rd.*; do
  python3 -B $HERE/pm4_check.py $capture --mesa $OUT/mesa > $capture.check || { tail -8 $capture.check; exit 1; }
  n=$((n+1))
done
[[ $n == 1 ]]
echo "PASS the commands of that process: $(grep -c '^PASS' $RUN/desktop.rd.*.check) checked, $(awk '/packets,/ {print $1" packets"}' $RUN/desktop.rd.*.check)"
echo 'PASS the native route plug-in on the host'

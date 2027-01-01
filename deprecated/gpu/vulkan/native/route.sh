#!/bin/zsh
# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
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
# The translation layer with our bridge, which the bundle carries since 27.3-0.0.12 (../translator/build.sh).
TRANSLATOR=$ROOT/build/surface-m7/translator/out/libxnu_m2v.dylib
[[ -f $TRANSLATOR ]] || { echo 'run ../translator/build.sh first'; exit 1; }
[[ -f $OUT/both/libvulkan_freedreno.dylib && -x $ONE/SurfaceNative.app/Contents/MacOS/SurfaceNative ]] || { echo 'run stage0.sh and stage1.sh first'; exit 1; }
rm -rf $RUN
mkdir -p $RUN/GPUBundles $RUN/logs $RUN/said
# As in /Library/GPUBundles: the two bundles side by side.
ln -s $CPU $RUN/GPUBundles/XnuCpuMetal.bundle
python3 -B $HERE/build_route.py $ROOT/refs/AFK-surf_xnulinux $CPU $OUT/both/libvulkan_freedreno.dylib $TRANSLATOR $RUN/GPUBundles/$NAME.bundle > $RUN/build.log 2>&1 || { tail -5 $RUN/build.log; exit 1; }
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
# 27.3-0.0.13. dyld takes the arm64e half of the driver also for the programs here, the half that system processes use on the
# Surface. It is built without Mesa's assertions, so a shader the compiler gets wrong runs there and is not noticed here:
# 27.3-0.0.12 went to the Surface with one. CHECKED is the same bundle with the arm64 driver alone, which looks at the
# registers of every shader it compiles and ends the process when one does not hold what it should.
asserting() {  # asserting BUNDLE DRIVER: puts DRIVER, for arm64 alone, into BUNDLE
  cp $2 $1/Contents/Frameworks/libvulkan_freedreno.dylib
  [[ "$(lipo -archs $1/Contents/Frameworks/libvulkan_freedreno.dylib)" == arm64 ]] && LC_ALL=C grep -q -a 'ra validation fail' $1/Contents/Frameworks/libvulkan_freedreno.dylib
  codesign -f -s - --timestamp=none $1/Contents/Frameworks/libvulkan_freedreno.dylib $1 2> /dev/null
}
mkdir -p $RUN/checked
ln -s $CPU $RUN/checked/XnuCpuMetal.bundle
cp -R $PLUG $RUN/checked/$NAME.bundle
CHECKED=$RUN/checked/$NAME.bundle
asserting $CHECKED $OUT/build-tu/src/freedreno/vulkan/libvulkan_freedreno.dylib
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
# 27.3-0.0.8: macOS's OpenGL renderer accepts the device; with the CPU plug-in of xnulinux it ends the process, as it did Safari.
# 27.3-0.0.13: what SwiftUI draws with, this Mac's own RenderBox, on the driver with the assertions. The driver of 27.3-0.0.12
# is the control: it must end at the shader that stopped the desktop on the Surface.
mkdir -p $RUN/box
clang++ -std=c++17 -O1 -fobjc-arc -Wall -Wextra -Werror $ROOT/tests/gpu/renderbox.mm -framework Foundation -framework Metal -framework CoreGraphics -framework CoreText -o $RUN/box/ControlCenter
box() {  # box NAME BUNDLE CLASS
  env KMD_DESKTOP=2 KMD_APP=7 KMD_WATCH=1 KMD_PARTS=$RUN/box/$1.parts XNU_CPU_METAL_CACHE_DIR=$RUN/box/$1.cache MESA_SHADER_CACHE_DISABLE=true \
    DYLD_INSERT_LIBRARIES=$RUN/libkmd_host.dylib $RUN/box/ControlCenter $2 $3 > $RUN/box/$1.out 2> $RUN/box/$1.err
}
box new $CHECKED ${NAME}Device || { echo 'RenderBox'; tail -2 $RUN/box/new.out; grep -a -m3 'ra validation\|FAILED\|Assertion' $RUN/box/new.err; exit 1; }
grep -q '^done: 25 pictures of 400 shapes, Adreno (TM) X2-85' $RUN/box/new.out && ! grep -a 'FAILED\|ra validation' $RUN/box/new.err
B12=$ROOT/build/surface-m7/27.3-0.0.12/plugin/SurfaceNative_27_3_0_0_12.bundle
if [[ $VERSION != 27.3-0.0.12 && -d $B12 ]]; then
  cp -R $B12 $RUN/checked/
  lipo -thin arm64 $B12/Contents/Frameworks/libvulkan_freedreno.dylib -output $RUN/box/before.dylib
  asserting $RUN/checked/${B12:t} $RUN/box/before.dylib
  if box old $RUN/checked/${B12:t} SurfaceNative_27_3_0_0_12Device || ! grep -q -a 'ra validation fail' $RUN/box/old.err; then echo 'the check no longer shows the fault'; exit 1; fi
  echo 'the driver of 27.3-0.0.12 is found out by RenderBox'
fi
echo "PASS RenderBox: $(sed 's/^done: //;s/, Adreno.*//' $RUN/box/new.out), every shader checked by the compiler"
mkdir -p $RUN/gl
clang++ -std=c++17 -O1 -fobjc-arc -Wall -Wextra -Werror -DGL_CHECK_LIBRARY -dynamiclib $HERE/gl_check.mm -framework Foundation -framework Metal -framework OpenGL -o $RUN/gl/libgl_check.dylib
clang++ -std=c++17 -O1 -fobjc-arc -Wall -Wextra -Werror $HERE/gl_check.mm -framework Foundation -framework Metal -framework OpenGL -o $RUN/gl/gl_check
gl() {  # gl BUNDLE CLASS
  env KMD_DESKTOP=2 KMD_APP=1 KMD_WATCH=1 KMD_PARTS=$RUN/gl/parts XNU_CPU_METAL_CACHE_DIR=$RUN/gl/cache MESA_SHADER_CACHE_DISABLE=true \
    DYLD_INSERT_LIBRARIES=$RUN/libkmd_host.dylib:$RUN/gl/libgl_check.dylib $RUN/gl/gl_check $1 $2 > $RUN/gl/$2.out 2> $RUN/gl/$2.err
}
gl $PLUG ${NAME}Device || { echo 'the OpenGL renderer refuses the device'; tail -3 $RUN/gl/${NAME}Device.out $RUN/gl/${NAME}Device.err; exit 1; }
if gl $RUN/GPUBundles/XnuCpuMetal.bundle XnuCpuMetalDevice || ! grep -q 'Unknown GPU!!' $RUN/gl/XnuCpuMetalDevice.err; then echo 'the check no longer shows the fault'; exit 1; fi
# 5. Beside the others; no capture is written (KMD_WATCH).
mkdir -p $RUN/windows
clang++ -std=c++17 -O1 -fobjc-arc -Wall -Wextra -Werror $HERE/window_stress.mm -framework Foundation -framework Metal -framework IOSurface -o $RUN/windows/WindowServer
xcrun -sdk macosx metal -c -mmacosx-version-min=27.0 $HERE/shaders/scenes.metal -o $RUN/windows/scenes.air
xcrun -sdk macosx metallib $RUN/windows/scenes.air -o $RUN/windows/scenes.metallib
# 27.3-0.0.9: in the limits of WebKit's process that draws Safari's pages, as this Mac's macOS has them: without the names that
# our kernel answers (surface-desktop/0001) no device, with them the Adreno, and the pages are drawn in place.
mkdir -p $RUN/sandbox
python3 -B - $RUN/sandbox $ROOT/kernel/patches/surface-desktop/0001-page-size-in-a-sandbox.patch <<'PY'
import re, sys
from pathlib import Path
lines = open("/System/Library/Frameworks/WebKit.framework/Versions/A/Resources/com.apple.WebKit.GPUProcess.sb").read().split("\n")
def form(start):    # one whole expression, from the line that begins with START
    first, = [i for i, l in enumerate(lines) if l.startswith(start)]
    depth, taken = 0, []
    for l in lines[first:]:
        taken.append(l)
        code = l.split(";")[0]
        depth += code.count("(") - code.count(")")
        if depth <= 0: return "\n".join(taken)
names = re.findall(r'strcmp\(name, "([a-z._]+)"\)', Path(sys.argv[2]).read_text())
assert names == ["hw.pagesize", "hw.pagesize_compat"], names
for name, extra in (("webkit", ""), ("ours", '(allow sysctl-read (sysctl-name "%s"))' % '" "'.join(names))):
    text = ["(version 1)", "(allow default)", "(deny sysctl-read)", form("(allow sysctl-read"), extra, form("(when (defined? 'syscall-unix)"),
            '(deny file-read-data (literal "/dev/urandom") (literal "/dev/null"))']
    (Path(sys.argv[1])/(name+".sb")).write_text("\n".join(text)+"\n")
PY
clang++ -std=c++17 -O1 -fobjc-arc -Wall -Wextra -Werror $HERE/sandbox_check.mm -framework Foundation -framework Metal -framework IOSurface -lsandbox -o $RUN/sandbox/sandbox_check
limited() {  # limited PROFILE
  env KMD_DESKTOP=2 KMD_APP=1 KMD_WATCH=1 KMD_PARTS=$RUN/sandbox/$1.parts XNU_CPU_METAL_CACHE_DIR=$RUN/sandbox/$1.cache DYLD_INSERT_LIBRARIES=$RUN/libkmd_host.dylib \
    $RUN/sandbox/sandbox_check $PLUG ${NAME}Device $RUN/windows/scenes.metallib $RUN/sandbox/$1.sb > $RUN/sandbox/$1.out 2> $RUN/sandbox/$1.err
}
if limited webkit || ! grep -q 'page -1' $RUN/sandbox/webkit.out; then echo 'the check no longer shows the fault'; exit 1; fi
limited ours || { cat $RUN/sandbox/ours.out; grep -v '^KMD' $RUN/sandbox/ours.err | tail -5; exit 1; }
cat $RUN/sandbox/ours.out
(( $(sed -n 's/^KMD HOST .* borrowed=\([0-9]*\) .*/\1/p' $RUN/sandbox/ours.err) >= 60 )) || { echo 'the pages were copied'; exit 1; }
windows() {  # windows NAME [VARIABLE=value ...]
  local name=$1; shift
  env KMD_DESKTOP=2 KMD_WATCH=1 KMD_GPU_US=1000 KMD_PARTS=$RUN/windows/$name.parts XNU_CPU_METAL_CACHE_DIR=$RUN/windows/$name.cache MESA_SHADER_CACHE_DISABLE=true \
    DYLD_INSERT_LIBRARIES=$RUN/libkmd_host.dylib "$@" $RUN/windows/WindowServer $PLUG ${NAME}Device $RUN/windows/scenes.metallib 120 \
    > $RUN/windows/$name.out 2> $RUN/windows/$name.err &
  local pid=$!
  wait $pid || { echo "windows $name failed"; tail -3 $RUN/windows/$name.out $RUN/windows/$name.err; exit 1; }
  mv /private/var/tmp/SurfaceNative-$VERSION-$pid.log $RUN/said/windows-$name.log
}
(windows right SURFACE_WATCH_US=1) > $RUN/windows/right.go 2>&1 &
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
  "checked Dock KMD_DESKTOP=2 KMD_APP=7 SURFACE_NATIVE_FRONT=${(q)CHECKED}"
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
# 27.3-0.0.7: WindowServer's log names what it called and how long that took (SurfaceWatch.h).
for op in xm2v_render_pipeline_new xm2v_texture_new xm2v_command_buffer_commit; do
  grep -qE "^SurfaceNative slow: at=[0-9]+ us=[0-9]+ op=$op\$" $RUN/said/windows-right.log || { echo "no time of $op"; bad=1; }
done
# (From 27.3-0.0.8 to 27.3-0.0.10 it did not look at its threads; since 27.3-0.0.11 it does again, when 20 ms pass without a
# commit. Whether that happens here depends on this Mac, so nothing is asked of it; tests/gpu/watch.cpp checks the lines.)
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
log = {n: (run/(n+".log")).read_text() for n in ("desktop", "app", "checked", "last", "other", "asked", "gone", "closed", "late", "never", "slow", "stuck")}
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
# (How many submissions there are depends on how fast the GPU is: the translation layer joins what is committed while two are
# under way. 659 until 27.3-0.0.11, whose layer joined less; the draws are counted below.)
assert f["opens"] == "3" and f["refused"] == "0" and int(f["submit"]) > 30 and int(f["import"]) > 0, f
assert f["borrow"] == "2" and int(f["snooped"]) == int(f["borrowed"]) == int(f["import"]) and f["syncs"] == "0", f
# The front end's messages are in the file too, and none is of a lost device or of a commit that failed.
assert "metal2vulkan:" not in said["desktop"] and "FAILED" not in said["desktop"], said["desktop"][:900]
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
    assert h["opens"] == "3" and int(h["submit"]) > 30 and int(h["import"]) > 0 and h["borrow"] == "2" and int(h["maps"]) == int(h["unmaps"]), (name, h)
    # (Whether one ever waits for its turn is chance since the layer joins its submissions; tests/gpu/trial.cpp makes it so.)
    assert int(h["flying"]) <= 2, (name, h)
print("PASS an application beside WindowServer: 58 scenes in the first and in the last place, %s submissions, at most %s in the ring, %s waited for their turn, nothing left behind" % (h["submit"], h["flying"], h["turns"]))
told = sorted(l.split("] ")[1] for l in (run/"said"/"apps.txt").read_text().splitlines() if l.startswith("Dock["))
assert told == sorted(["GPU", "GPU", "GPU", "CPU: asked for", "CPU: no place, or no GPU service", "CPU: no place, or no GPU service"]), told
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
# 27.3-0.0.13: the same scenes where the compiler checks what it makes.
assert 'device "Adreno (TM) X2-85' in log["checked"] and log["checked"].count("\nsaved scene ") == 58 and log["checked"].rstrip().endswith("PASS scenes")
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
  # 1.5 ms, none of the missing ones draws), what they draw does not. (1228 until 27.3-0.0.11, with the draws of the older
  # translation layer's own check of the driver.)
  grep -q 'CP_DRAW_INDX_OFFSET=1225[, ]' $capture.check || { grep '^opcodes' $capture.check; exit 1; }
done
echo "PASS the commands of the three processes: $(cat $RUN/{desktop,app,last}.rd.*.check | grep -c '^PASS') captures checked, $(awk '/packets,/ {print $1" packets"}' $RUN/desktop.rd.*.check)"

# 27.3-0.0.12. Which uses of a picture still copy it. Pictures over IOSurfaces lie on the surfaces' own pages; and a pass that
# reads the picture it draws into reads it in place, where the translation layer until 27.3-0.0.11 copied it whole each time,
# which on the Surface was 3 to 38 MiB in each frame of the window system. Hundreds of combinations of format, usage, view and
# way of drawing, by the driver's own count: none whose usage is declared may copy, from the first frame on. The version before
# is the control.
mkdir -p $RUN/copies
xcrun metal -std=metal3.2 $ROOT/tests/gpu/copies.metal -o $RUN/copies/copies.metallib
clang++ -std=c++17 -O1 -fobjc-arc -Wall -Wextra -Werror -Wno-four-char-constants $ROOT/tests/gpu/copies.mm -framework Foundation -framework Metal -framework IOSurface -o $RUN/copies/WindowServer
copies() {  # copies NAME BUNDLE CLASS VERSION
  mkdir -p $RUN/copies/$1
  # KMD_WATCH: the stand-in writes no capture, which would be some 170 GB here.
  env KMD_DESKTOP=2 KMD_GPU_US=50 KMD_WATCH=1 KMD_PARTS=$RUN/copies/$1/parts XNU_CPU_METAL_CACHE_DIR=$RUN/copies/$1/cache MESA_SHADER_CACHE_DISABLE=true SURFACE_WATCH_BEAT_US=100000 \
    DYLD_INSERT_LIBRARIES=$RUN/libkmd_host.dylib $RUN/copies/WindowServer $2 $3 $RUN/copies/copies.metallib > $RUN/copies/$1.out 2> $RUN/copies/$1.err &
  local pid=$!
  wait $pid || { echo "copies $1 failed"; tail -3 $RUN/copies/$1.out $RUN/copies/$1.err; exit 1; }
  mv /private/var/tmp/SurfaceNative-$4-$pid.log $RUN/said/copies-$1.log
}
B11=$ROOT/build/surface-m7/27.3-0.0.11/plugin
copies new $CHECKED ${NAME}Device $VERSION
[[ $VERSION != 27.3-0.0.11 && -d $B11/SurfaceNative_27_3_0_0_11.bundle ]] && copies old $B11/SurfaceNative_27_3_0_0_11.bundle SurfaceNative_27_3_0_0_11Device 27.3-0.0.11
python3 -B - $RUN <<'PY'
import re, sys
from pathlib import Path
run = Path(sys.argv[1])
def read(name):
    lines = (run/"copies"/(name+".out")).read_text().splitlines()
    assert re.fullmatch(r"done: (\d+) combinations drawn, (\d+) copy, Adreno .*", lines[-1]), lines[-1]
    drawn, copy = map(int, re.findall(r"(\d+) (?:combinations|copy)", lines[-1]))
    assert copy == len(lines)-1
    return drawn, [l.split() for l in lines[:-1]]
drawn, copy = read("new")
said = (run/"said/copies-new.log").read_text(errors="replace")
# Each combination is drawn (178 more than Metal's validation would let through: a target that is not declared as one, a mask
# that is read), and none copies.
assert drawn == said.count("\ncopies: ") >= 3000 and "FAILED" not in said and not copy, (drawn, copy[:6], re.findall(".*FAILED.*", said)[:3])
last = re.findall(r"^SurfaceNative route: copies: at=\d+ commits=(\d+) to-image (\d+), (\d+) KiB; to-buffer (\d+), \d+ KiB; image-to-image (\d+), (\d+) KiB$", said, re.M)[-1]
print("PASS pictures in place: %d combinations drawn over surfaces and in private memory, none copies; %s copies in %s command buffers, of the plug-in's own start" %
      (drawn, int(last[1])+int(last[3])+int(last[4]), last[0]))
if (run/"copies/old.out").exists():
    before, was = read("old")
    own = [l for l in was if l[3] == "self" and l[1] == "rt"]
    assert len(own) >= 20, "the check no longer shows the fault"
    # And the log of the version before says so by its sums; the new one also says which copies they were.
    print("     27.3-0.0.11 copied in %d of %d, %d of them a pass that reads the picture it draws into" % (len(was), before, len([l for l in was if l[3] == "self"])))
assert not re.search(r"route: copied: at=\d+$", said, re.M)
PY
# 27.3-0.0.14. Windows, videos and images in memory at the sizes of the Surface's log lie in place, with the Surface's pages of
# 4 KiB. 27.3-0.0.15: so do icons, but for those that begin where the hardware cannot; a pass with a memoryless texture beside the
# screen is drawn straight into memory, not in tiles; and windows that open one after another find the memory of the last one.
# 27.3-0.0.13 is the control for the first and the last, 27.3-0.0.14 for the tiles.
mkdir -p $RUN/surfaces
clang++ -std=c++17 -O1 -fobjc-arc -Wall -Wextra -Werror -Wno-four-char-constants -Wno-multichar $ROOT/tests/gpu/surfaces.mm -framework Foundation -framework Metal -framework IOSurface -o $RUN/surfaces/WindowServer
surfaces() {  # surfaces NAME BUNDLE CLASS VERSION [passes]
  mkdir -p $RUN/surfaces/$1
  local -a way
  way=(KMD_WATCH=1)
  [[ ${5:-} == passes ]] && way=(KMD_CAPTURE=$RUN/surfaces/$1.rd)
  env KMD_DESKTOP=2 KMD_GPU_US=50 $way KMD_PAGE=4096 KMD_PARTS=$RUN/surfaces/$1/parts XNU_CPU_METAL_CACHE_DIR=$RUN/surfaces/$1/cache MESA_SHADER_CACHE_DISABLE=true SURFACE_WATCH_BEAT_US=100000 \
    DYLD_INSERT_LIBRARIES=$RUN/libkmd_host.dylib $RUN/surfaces/WindowServer $2 $3 $RUN/copies/copies.metallib ${5:-} > $RUN/surfaces/$1.out 2> $RUN/surfaces/$1.err &
  local pid=$!
  wait $pid || { echo "surfaces $1 failed"; tail -3 $RUN/surfaces/$1.out $RUN/surfaces/$1.err; exit 1; }
  cp $VAR/SurfaceNative-$4-$pid.log $RUN/said/surfaces-$1.log
  rm $VAR/SurfaceNative-$4-$pid.log
}
VAR=/private/var/tmp
B13=$ROOT/build/surface-m7/27.3-0.0.13/plugin
B14=$ROOT/build/surface-m7/27.3-0.0.14/plugin
typeset -a SEEN
(surfaces new $CHECKED ${NAME}Device $VERSION) & SEEN+=($!)
(surfaces new-passes $CHECKED ${NAME}Device $VERSION passes) & SEEN+=($!)
[[ -d $B13/SurfaceNative_27_3_0_0_13.bundle ]] && { (surfaces old $B13/SurfaceNative_27_3_0_0_13.bundle SurfaceNative_27_3_0_0_13Device 27.3-0.0.13) & SEEN+=($!); }
[[ -d $B14/SurfaceNative_27_3_0_0_14.bundle ]] && { (surfaces old-passes $B14/SurfaceNative_27_3_0_0_14.bundle SurfaceNative_27_3_0_0_14Device 27.3-0.0.14 passes) & SEEN+=($!); }
for pid in $SEEN; do wait $pid || exit 1; done
python3 -B - $RUN <<'PY'
import collections, mmap, re, struct, sys
from pathlib import Path
run = Path(sys.argv[1])/"surfaces"
def read(name):
    lines = (run/(name+".out")).read_text().splitlines()
    icons, done, memory = lines[-3:]
    icons = [int(x) for x in re.fullmatch(r"icons: (\d+) copied that begin between two lines, (\d+) others", icons).groups()]
    done = [int(x) for x in re.fullmatch(r"done: (\d+) pictures read, (\d+) copied, (\d+) refused, rows of images (\d+), Adreno .*", done).groups()]
    memory = [int(x) for x in re.fullmatch(r"memoryless: 48 textures for a window that opens; the kernel was asked (\d+), (\d+), (\d+) times; it gave (\d+) MiB at most", memory).groups()]
    return done, icons, memory, lines[:-3]
def ways(name):
    """The render modes that the captured commands set: CP_SET_MARKER with one word, by its low bits."""
    odd = lambda v: bin(v).count("1") & 1 ^ 1
    word = struct.pack("<I", 0x70000000 | 1 | odd(1) << 15 | 0x65 << 16 | odd(0x65) << 23)
    seen = collections.Counter()
    for path in run.glob(name+".rd.*"):
        with open(path, "rb") as f, mmap.mmap(f.fileno(), 0, access=mmap.ACCESS_READ) as m:
            at = m.find(word)
            while at >= 0:
                if at % 4 == 0: seen[struct.unpack_from("<I", m, at+4)[0] & 15] += 1
                at = m.find(word, at+4)
        path.unlink()
    assert re.match(r"done: 8 passes, Adreno", (run/(name+".out")).read_text())
    return seen
DIRECT, TILE = 1, 4
done, icons, memory, which = read("new")
said = (run.parent/"said/surfaces-new.log").read_text(errors="replace")
assert done == [483, 0, 0, 64] and icons == [66, 0] and "FAILED" not in said, (done, icons, which[:6])
assert memory[1] <= 6 and memory[2] <= 6, memory
passes = ways("new-passes")
assert passes[DIRECT] >= 8 and not passes[TILE], passes
print("PASS windows, videos, images and icons in place: %d read, none copied but the %d that begin where the hardware cannot read" % (done[0], icons[0]))
print("PASS memoryless textures: 8 passes over the screen, none in tiles; for a window that opens the kernel is asked %d times for 4 MiB and more, then %d and %d; %d MiB at most" % tuple(memory))
if (run/"old.out").exists():
    done, _, was, _ = read("old")
    assert done[1] >= 200 and min(was[1:]) >= 10, "the check no longer shows the fault"
    print("     27.3-0.0.13 copied %d, and asked %d, %d and %d times; %d MiB at most" % (done[1], *was))
if (run/"old-passes.out").exists():
    passes = ways("old-passes")
    assert passes[TILE] >= 8, ("the check no longer shows the fault", passes)
    print("     27.3-0.0.14 cut each pass into %d tiles" % (passes[TILE]//(passes[2] or 1)))
PY
echo 'PASS the native route plug-in on the host'

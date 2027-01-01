#!/bin/zsh
# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
# Stage 0 of the native route, on the Mac only: build Mesa's Adreno Vulkan
# driver (Turnip) with the Darwin kernel backend. stage1.sh runs it.
# Nothing here touches a GPU, the T5 or the network: meson may not download.
#
#   drivers/gpu/native/stage0.sh [--rebuild]
#
# Inputs that must already be on this Mac:
#   build/surface-m7/desktop-r11/air/third_party/mesa   Mesa bbeb2dc (MIT) and its build venv
#   refs/UniXNU_UniXNU/patches/mesa                     turnip-darwin-kmd, turnip-empty-scissor and three more below (60f7305)
#   third_party/snapdragon-hackintosh/stage1-kc/native-gpu/NativeAdrenoABI.h        the kernel interface (MIT)
#   build/surface-m5/upstream-xnulinux/.../XnuCpuMetal.bundle   the Metal front end in use today
set -eu
ROOT=${0:a:h:h:h:h}
HERE=$ROOT/drivers/gpu/native
OUT=$ROOT/build/surface-m7/native-route
AIR=$ROOT/build/surface-m7/desktop-r11/air
UP=$ROOT/refs/UniXNU_UniXNU/patches/mesa
FRONT=$ROOT/build/surface-m5/upstream-xnulinux/v2026.12.7/XnuCpuMetal.bundle
export PATH=$ROOT/build/surface-m7/desktop-r11/venv/bin:$PATH
mkdir -p $OUT/abi
[[ ${1:-} == --rebuild ]] && rm -rf $OUT/mesa $OUT/build-tu

if [[ ! -d $OUT/mesa ]]; then
  /bin/cp -cR $AIR/third_party/mesa $OUT/mesa
  cd $OUT/mesa
  git checkout -q -- .
  [[ $(git rev-parse HEAD) == bbeb2dca9feed6ac88d71234a9dc5ae8aeed4275 ]]
  # Building on macOS: the parser stub and the bison 2.3 changes of air2ir3.
  for p in $AIR/patches/0*.patch; do git apply $p; done
  cp $AIR/patches/ir3_parse_stub.c $AIR/patches/ir3_parser.h src/freedreno/ir3/
  # Upstream's backend was written for Mesa 85fda3b. Two hunks do not apply to
  # bbeb2dc; our patch carries them, the BO alignment argument that bbeb2dc
  # added, and one field that another upstream patch defines.
  git apply --reject --exclude='src/vulkan/wsi/*' $UP/turnip-darwin-kmd.patch > /dev/null 2>&1 || true
  [[ $(find . -name '*.rej' | sort | tr '\n' ' ') == './src/freedreno/vulkan/tu_device.cc.rej ./src/freedreno/vulkan/tu_knl.h.rej ' ]]
  find . -name '*.rej' -delete
  git apply $UP/turnip-empty-scissor.patch
  git apply $HERE/patches/0001-turnip-darwin-kmd-on-mesa-bbeb2dc.patch
  git apply $HERE/patches/0002-turnip-tell-the-kernel-of-threaded-submission.patch
  git apply $HERE/patches/0003-turnip-cut-a-long-submission-between-command-buffers.patch
  # 27.3-0.0.10. The first closes a race in which a buffer freed on one thread cleared the one that another had just made; the
  # second takes back what the GPU is done with before it asks the kernel for more.
  git apply $UP/turnip-darwin-bo-finish-clears-under-lock.patch
  git apply $UP/turnip-darwin-sweep-retired-on-cache-miss.patch
  git apply $HERE/patches/0004-turnip-keep-unbacked-attachments-in-tile-memory.patch
  git apply $HERE/patches/0005-turnip-no-buffer-across-a-4-gib-line.patch
  # An image over an IOSurface's own pages. Without it each such texture has a second image that is copied in and out.
  git apply $UP/turnip-host-import-images.patch
  git apply $HERE/patches/0006-turnip-colour-order-of-linear-images-in-tile-memory.patch
  # 27.3-0.0.11. What the driver copies between buffers and images, counted for the plug-in's log.
  git apply $HERE/patches/0007-turnip-count-what-is-copied.patch
  # 27.3-0.0.12. And which copies those are; and a draw that reads its own target stays out of tile memory in every render pass.
  git apply $HERE/patches/0008-turnip-say-what-is-copied.patch
  git apply $HERE/patches/0009-turnip-feedback-loop-in-each-render-pass.patch
  git apply $HERE/patches/0010-ir3-shared-ra-keeps-preferred-registers.patch
  # 27.3-0.0.14. A window whose height is no multiple of 4 lies on its surface's pages too.
  git apply $HERE/patches/0011-turnip-no-rows-beyond-an-image-that-is-only-read.patch
  # 27.3-0.0.15. The memory of memoryless textures is kept for the next ones.
  git apply $HERE/patches/0012-turnip-keep-the-memory-of-passing-textures.patch
fi
# A tree from before a patch was added does not have it.
grep -q 'iview->image->mem->lazy && !iview->image->mem->bo' $OUT/mesa/src/freedreno/vulkan/tu_cmd_buffer.cc &&
  grep -q 'No buffer across a 4 GiB line' $OUT/mesa/src/freedreno/vulkan/tu_knl_darwin.cc &&
  grep -q 'external_handle_types & ~host_types' $OUT/mesa/src/freedreno/vulkan/tu_image.cc &&
  grep -q 'GMEM holds drawn colour in shader order' $OUT/mesa/src/freedreno/vulkan/tu_clear_blit.cc &&
  grep -q 'PUBLIC uint64_t tu_surface_copies' $OUT/mesa/src/freedreno/vulkan/tu_clear_blit.cc &&
  grep -q 'PUBLIC uint64_t tu_surface_shapes' $OUT/mesa/src/freedreno/vulkan/tu_clear_blit.cc &&
  grep -q 're-applies disable_gmem on consecutive feedback passes' $OUT/mesa/src/freedreno/vulkan/tu_cmd_buffer.cc &&
  grep -q 'const bool exact_linear_height' $OUT/mesa/src/freedreno/vulkan/tu_image.cc &&
  grep -q "drops the low 6 bits of a linear image's address" $OUT/mesa/src/freedreno/fdl/fd6_layout.c &&
  grep -q 'define DARWIN_PASSING_KEEP_S' $OUT/mesa/src/freedreno/vulkan/tu_knl_darwin.cc &&
  ! grep -q tu_surface_discard $OUT/mesa/src/freedreno/vulkan/tu_cmd_buffer.cc &&
  ! grep -q ir3_ra_handle_unavailable_merge_set $OUT/mesa/src/freedreno/ir3/ir3_shared_ra.c || { echo 'the tree lacks a patch: run with --rebuild'; exit 1; }
# 27.3-0.0.11. The driver names itself by the sources it was built from, patches included, where Mesa would name its own commit
# alone. The Metal front end keeps what it learnt of a driver on disk under that name: on the Surface 27.3-0.0.10's driver, which
# can lay an image over an IOSurface's pages, went by the name of the one before, and was judged by its answer that it cannot.
export MESA_GIT_SHA1_OVERRIDE=$(cd $OUT/mesa && { git diff HEAD; git ls-files --others --exclude-standard | LC_ALL=C sort | xargs cat; } | shasum | cut -c1-10)
[[ ${#MESA_GIT_SHA1_OVERRIDE} == 10 && $MESA_GIT_SHA1_OVERRIDE != bbeb2dca9f ]]
# Copied only when it differs: a new date on it would build the driver again, and the binary carries the dates of its object files.
cmp -s $ROOT/third_party/snapdragon-hackintosh/stage1-kc/native-gpu/NativeAdrenoABI.h $OUT/abi/NativeAdrenoABI.h || cp $ROOT/third_party/snapdragon-hackintosh/stage1-kc/native-gpu/NativeAdrenoABI.h $OUT/abi/
cd $OUT
if [[ ! -f build-tu/build.ninja ]]; then
  meson setup build-tu mesa --wrap-mode=nodownload -Dbuildtype=debugoptimized -Dplatforms= -Dgallium-drivers= \
    -Dvulkan-drivers=freedreno -Dfreedreno-kmds=darwin -Dtu-darwin-abi-dir=$OUT/abi -Dopengl=false -Dgles1=disabled \
    -Dgles2=disabled -Dglx=disabled -Degl=disabled -Dgbm=disabled -Dllvm=disabled -Dshared-llvm=disabled -Dtools= \
    -Dvideo-codecs= -Dzstd=disabled -Dxmlconfig=disabled -Dvalgrind=disabled -Dlibunwind=disabled > setup.log 2>&1
  ! grep -q '^Downloading' setup.log
fi
ninja -C build-tu -j8 src/freedreno/vulkan/libvulkan_freedreno.dylib > build.log 2>&1 || { grep -m5 'error:' build.log; exit 1; }
DRIVER=$OUT/build-tu/src/freedreno/vulkan/libvulkan_freedreno.dylib

# rc15: the same sources for arm64e (arm64e.cross), and both in one file for
# the plug-in that WindowServer loads. The arm64 driver above stays as it is:
# it is the one the test tool carries and every host check runs.
if [[ ! -f build-tu-arm64e/build.ninja ]]; then
  meson setup build-tu-arm64e mesa --cross-file $HERE/arm64e.cross --wrap-mode=nodownload -Dbuildtype=debugoptimized -Dplatforms= -Dgallium-drivers= \
    -Dvulkan-drivers=freedreno -Dfreedreno-kmds=darwin -Dtu-darwin-abi-dir=$OUT/abi -Dopengl=false -Dgles1=disabled \
    -Dgles2=disabled -Dglx=disabled -Degl=disabled -Dgbm=disabled -Dllvm=disabled -Dshared-llvm=disabled -Dtools= \
    -Dvideo-codecs= -Dzstd=disabled -Dxmlconfig=disabled -Dvalgrind=disabled -Dlibunwind=disabled > setup-arm64e.log 2>&1
  ! grep -q '^Downloading' setup-arm64e.log
fi
ninja -C build-tu-arm64e -j8 src/freedreno/vulkan/libvulkan_freedreno.dylib > build-arm64e.log 2>&1 || { grep -m5 'error:' build-arm64e.log; exit 1; }
[[ "$(lipo -archs build-tu-arm64e/src/freedreno/vulkan/libvulkan_freedreno.dylib)" == arm64e ]]
mkdir -p both
lipo -create $DRIVER build-tu-arm64e/src/freedreno/vulkan/libvulkan_freedreno.dylib -output both/libvulkan_freedreno.dylib
# The arm64 half of it is the arm64 driver, byte for byte.
lipo -thin arm64 both/libvulkan_freedreno.dylib -output both/arm64.check && cmp both/arm64.check $DRIVER

# Both halves carry the new name and not Mesa's own.
for half in $DRIVER build-tu-arm64e/src/freedreno/vulkan/libvulkan_freedreno.dylib; do
  LC_ALL=C grep -q -a "(git-$MESA_GIT_SHA1_OVERRIDE)" $half && ! LC_ALL=C grep -q -a '(git-bbeb2dca9f)' $half || { echo "the driver does not carry its name: $half"; exit 1; }
done

echo "PASS stage 0: $DRIVER and both/libvulkan_freedreno.dylib ($(lipo -archs both/libvulkan_freedreno.dylib)), the driver is git-$MESA_GIT_SHA1_OVERRIDE"

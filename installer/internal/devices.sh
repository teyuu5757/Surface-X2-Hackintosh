#!/bin/sh
# SPDX-License-Identifier: MIT
# 27.3-0.1.10. Runs on the Surface, in the macOS of its internal disk: what the sound, the sensors and the cameras need beside the kernel.
#
#   devices.sh              says what is there and what would come
#   devices.sh --install    brings it (as root)
#   devices.sh --remove     takes all of it away again (as root)
#
# Next to it are devices.sums and the folder files: data/ (firmware and settings of the machine's owner, from Microsoft's driver package),
# SurfaceAudio.driver, "Surface Camera.app", and surface-rotation with its launch agent (userspace/rotation/build.py). It writes to these places only:
#   /private/var/db/surface-2076                      data/, for the kernel's drivers, which read nothing that others than root can write
#   /Library/Audio/Plug-Ins/HAL/SurfaceAudio.driver   the speakers and the microphones for the system's sound service
#   /Applications/Surface Camera.app                  the camera extension; the system takes it only when the user starts this app
#   /usr/local/libexec/surface-rotation               turns the picture when the machine is held another way
#   /Library/LaunchAgents/org.surfacedarwin.rotation.plist   starts it, in the login window and for every user
#   /System/Volumes/Preboot/Cryptexes/ExclaveOS/...   one link: the system draws its light for cameras and microphones with a part that it looks
#                                                     for there, and its desktop ends without it (measured by Guoguang on 27.3)
export PATH=/usr/bin:/bin:/usr/sbin:/sbin LC_ALL=C
cd "$(dirname "$0")" || exit 1
stop() { echo "STOP: $*"; exit 1; }
DATA=/private/var/db/surface-2076 HAL=/Library/Audio/Plug-Ins/HAL/SurfaceAudio.driver APP="/Applications/Surface Camera.app"
TURN=/usr/local/libexec/surface-rotation JOB=/Library/LaunchAgents/org.surfacedarwin.rotation.plist
ASSETS=/System/Library/PrivateFrameworks/SILManagerAssets.framework
LINK=/System/Volumes/Preboot/Cryptexes/ExclaveOS/System/ExclaveKit$ASSETS

have() { [ -e "$1" ] && echo "  there: $1" || echo "  not there: $1"; }
look() { have "$DATA"; have "$HAL"; have "$APP"; have "$TURN"; have "$JOB"; have "$LINK"; }

if [ "$1" = --remove ]; then
    [ "$(id -u)" = 0 ] || stop "as root"
    rm -rf "$DATA" "$HAL" "$APP" "$TURN" "$JOB"
    [ -L "$LINK" ] && rm "$LINK"
    look
    echo "PASS: removed"
    exit 0
fi

# Whole, and nothing else beside it.
[ -s devices.sums ] && [ -d files ] || stop "devices.sums or files is not here"
[ "$(cd files && find . ! -type d | sed 's|^\./||' | sort)" = "$(sed 's/^[0-9a-f]*  //' devices.sums | sort)" ] || stop "files does not hold what devices.sums says"
(cd files && shasum -a 256 -c ../devices.sums >/dev/null 2>&1) || stop "the files did not arrive whole"
codesign --verify --strict files/SurfaceAudio.driver && codesign --verify --strict --deep "files/Surface Camera.app" && codesign --verify --strict files/surface-rotation || stop "a signature is not good"
echo "the files are whole"
look
[ "$1" = --install ] || exit 0
[ "$(id -u)" = 0 ] || stop "as root"

# Each beside its place first, then in one step.
bring() {   # from, to
    # What is there already stays as it is. This matters for the camera app: the system forgets the extension of an app that is taken away.
    if [ -e "$2" ] && diff -r "$1" "$2" >/dev/null 2>&1; then echo "  the same already: $2"; return; fi
    mkdir -p "$(dirname "$2")" && rm -rf "$2.new" && cp -R "$1" "$2.new" && chown -R root:wheel "$2.new" && chmod -R u=rwX,go=rX "$2.new" || stop "$2 could not be copied; the old one is as it was"
    rm -rf "$2.old"
    if [ -e "$2" ]; then mv "$2" "$2.old" || stop "$2 cannot be replaced"; fi
    mv "$2.new" "$2" || { [ -e "$2.old" ] && mv "$2.old" "$2"; stop "$2 could not be put in its place; the old one is back"; }
    rm -rf "$2.old"
}
bring files/data "$DATA"
bring files/SurfaceAudio.driver "$HAL"
bring "files/Surface Camera.app" "$APP"
bring files/surface-rotation "$TURN"
bring files/org.surfacedarwin.rotation.plist "$JOB"
[ -d "$ASSETS" ] || stop "$ASSETS is not in this system"
if [ ! -e "$LINK" ]; then
    mkdir -p "$(dirname "$LINK")" && ln -s "$ASSETS" "$LINK" || stop "the link for the system's camera light could not be made"
fi
(cd "$DATA" && for f in *; do [ "$(stat -f '%u %Lp' "$f")" = "0 644" ] || exit 1; done) || stop "the owner or the rights in $DATA are wrong"
codesign --verify --strict "$HAL" && codesign --verify --strict --deep "$APP" && codesign --verify --strict "$TURN" || stop "a signature is not good after copying"
sync
look
echo "PASS: installed; the system finds it after the next start"

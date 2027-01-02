#!/bin/sh
# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
# 27.3-0.1.10. Runs on the Surface, in the macOS of its internal disk: what the sound, the sensors and the cameras need beside the kernel.
#
#   devices.sh              says what is there and what would come
#   devices.sh --install    brings it (as root)
#   devices.sh --remove     takes all of it away again (as root)
#
# Next to it are devices.sums and the folder files. Only what is in files is brought, and nothing else is touched. It can hold data/ (firmware and settings of the machine's owner, from Microsoft's driver package),
# SurfaceAudio.driver, "Surface Camera.app", surface-rotation with its launch agent (userspace/rotation/build.py), surface-quit and surface-tidy with their jobs, the panel's colour profile, and x1e-absentd. It writes to these places only:
#   /private/var/db/surface-2076                      data/, for the kernel's drivers, which read nothing that others than root can write. The video
#                                                     unit's firmware lies there, too (video.sh), so it is filled file by file
#   /Library/Audio/Plug-Ins/HAL/SurfaceAudio.driver   the speakers and the microphones for the system's sound service
#   /Applications/Surface Camera.app                  the camera extension; the system takes it only when the user starts this app
#   /usr/local/libexec/surface-rotation               turns the picture when the machine is held another way
#   /Library/LaunchAgents/org.surfacedarwin.rotation.plist   starts it, in the login window and for every user
#   /usr/local/libexec/surface-quit                   27.3-0.10.30: when the system goes down, ends two helpers of the system that do not listen
#   /Library/LaunchDaemons/org.surfacedarwin.quit.plist      (userspace/quit); without it every restart waits five seconds for them
#   /usr/local/libexec/surface-tidy                   27.3-1.1.3: once a day, deletes our drivers' journals that are older than 30 days and not of the
#   /Library/LaunchDaemons/org.surfacedarwin.tidy.plist      newest 60 starts (userspace/tidy)
#   /Library/ColorSync/Profiles/SurfacePro13OLED.icc  27.3-1.1.21: the measured colours of the built-in panel (installer/panel_profile.py). surface-rotation
#                                                     chooses it once in each user's session; without the file the system describes the display itself
#   /usr/local/libexec/x1e-absentd                    27.3-0.7.0: Guoguang's stand-in for mobileactivationd and ospredictiond, which the kernel does not
#                                                     let run (k27-deny-exec) and starts this for: their clients get an answer at once, and the
#                                                     system does not try again every ten seconds. Also, com.apple.prngseedd is switched off, which
#                                                     feeds a security processor that is not there and did the same
#   com.apple.PerfPowerServices and ...Extended       27.3-0.9.35: switched on. They record how the battery is used, for "Battery" in System Settings.
#                                                     The image has them off, for without a Mac's SMC they asked for it without end; SMCMonitorCadence 0
#                                                     ends that (Guoguang's x1e-powerlog.sh)
#   /System/Volumes/Preboot/Cryptexes/ExclaveOS/...   one link: the system draws its light for cameras and microphones with a part that it looks
#                                                     for there, and its desktop ends without it (measured by Guoguang on 27.3)
export PATH=/usr/bin:/bin:/usr/sbin:/sbin LC_ALL=C
cd "$(dirname "$0")" || exit 1
stop() { echo "STOP: $*"; exit 1; }
DATA=/private/var/db/surface-2076 HAL=/Library/Audio/Plug-Ins/HAL/SurfaceAudio.driver APP="/Applications/Surface Camera.app"
ABSENT=/usr/local/libexec/x1e-absentd SEED=com.apple.prngseedd
RECORD="com.apple.PerfPowerServices com.apple.PerfPowerServicesExtended" PACE=/Library/Preferences/com.apple.powerlogd.plist
TURN=/usr/local/libexec/surface-rotation JOB=/Library/LaunchAgents/org.surfacedarwin.rotation.plist
QUIT=/usr/local/libexec/surface-quit QUITJOB=/Library/LaunchDaemons/org.surfacedarwin.quit.plist
TIDY=/usr/local/libexec/surface-tidy TIDYJOB=/Library/LaunchDaemons/org.surfacedarwin.tidy.plist
COLOR=/Library/ColorSync/Profiles/SurfacePro13OLED.icc
ASSETS=/System/Library/PrivateFrameworks/SILManagerAssets.framework
LINK=/System/Volumes/Preboot/Cryptexes/ExclaveOS/System/ExclaveKit$ASSETS

have() { [ -e "$1" ] && echo "  there: $1" || echo "  not there: $1"; }
look() { have "$DATA"; have "$HAL"; have "$APP"; have "$TURN"; have "$JOB"; have "$QUIT"; have "$QUITJOB"; have "$TIDY"; have "$TIDYJOB"; have "$COLOR"; have "$ABSENT"; have "$LINK"; }

if [ "$1" = --remove ]; then
    [ "$(id -u)" = 0 ] || stop "as root"
    rm -rf "$HAL" "$APP" "$TURN" "$JOB" "$QUIT" "$QUITJOB" "$TIDY" "$TIDYJOB" "$COLOR" "$ABSENT"
    launchctl enable "system/$SEED"
    for s in $RECORD; do launchctl disable "system/$s"; done
    defaults delete "$PACE" SMCMonitorCadence 2>/dev/null
    for f in adsp_dtbs.elf front.txt qcadsp8480.mbn rear.txt sensors.pack voice.txt factory.dat; do rm -f "$DATA/$f"; done
    [ -L "$LINK" ] && rm "$LINK"
    look
    echo "PASS: removed"
    exit 0
fi

# Whole, and nothing else beside it.
[ -s devices.sums ] && [ -d files ] || stop "devices.sums or files is not here"
[ "$(cd files && find . ! -type d | sed 's|^\./||' | sort)" = "$(sed 's/^[0-9a-f]*  //' devices.sums | sort)" ] || stop "files does not hold what devices.sums says"
(cd files && shasum -a 256 -c ../devices.sums >/dev/null 2>&1) || stop "the files did not arrive whole"
signed() { [ ! -e "$1" ] || codesign --verify --strict --deep "$1" || stop "the signature of $1 is not good"; }
signed files/SurfaceAudio.driver; signed "files/Surface Camera.app"; signed files/surface-rotation; signed files/x1e-absentd
echo "the files are whole"
look
[ "$1" = --install ] || exit 0
[ "$(id -u)" = 0 ] || stop "as root"

# Each beside its place first, then in one step.
bring() {   # from, to
    [ -e "$1" ] || return 0
    # What is there already stays as it is. This matters for the camera app: the system forgets the extension of an app that is taken away.
    if [ -e "$2" ] && diff -r "$1" "$2" >/dev/null 2>&1; then echo "  the same already: $2"; return; fi
    mkdir -p "$(dirname "$2")" && rm -rf "$2.new" && cp -R "$1" "$2.new" && chown -R root:wheel "$2.new" && chmod -R u=rwX,go=rX "$2.new" || stop "$2 could not be copied; the old one is as it was"
    rm -rf "$2.old"
    if [ -e "$2" ]; then mv "$2" "$2.old" || stop "$2 cannot be replaced"; fi
    mv "$2.new" "$2" || { [ -e "$2.old" ] && mv "$2.old" "$2"; stop "$2 could not be put in its place; the old one is back"; }
    rm -rf "$2.old"
}
for f in files/data/*; do bring "$f" "$DATA/${f##*/}"; done
bring files/SurfaceAudio.driver "$HAL"
bring "files/Surface Camera.app" "$APP"
bring files/surface-rotation "$TURN"
bring files/org.surfacedarwin.rotation.plist "$JOB"
bring files/surface-quit "$QUIT"
bring files/org.surfacedarwin.quit.plist "$QUITJOB"
bring files/surface-tidy "$TIDY"
bring files/org.surfacedarwin.tidy.plist "$TIDYJOB"
bring files/SurfacePro13OLED.icc "$COLOR"
bring files/x1e-absentd "$ABSENT"
[ ! -e files/x1e-absentd ] || { chmod 755 "$ABSENT" && launchctl disable "system/$SEED"; launchctl bootout "system/$SEED" 2>/dev/null; }
defaults write "$PACE" SMCMonitorCadence -int 0 && for s in $RECORD; do launchctl enable "system/$s"; done || stop "the record of the battery could not be switched on"
if [ -e "files/Surface Camera.app" ] && [ ! -e "$LINK" ]; then
    [ -d "$ASSETS" ] || stop "$ASSETS is not in this system"
    mkdir -p "$(dirname "$LINK")" && ln -s "$ASSETS" "$LINK" || stop "the link for the system's camera light could not be made"
fi
[ ! -d "$DATA" ] || (cd "$DATA" && for f in *; do [ "$(stat -f '%u %Lp' "$f")" = "0 644" ] || exit 1; done) || stop "the owner or the rights in $DATA are wrong"
signed "$HAL"; signed "$APP"; signed "$TURN"; signed "$ABSENT"
sync
look
echo "PASS: installed; the system finds it after the next start"

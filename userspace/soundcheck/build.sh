#!/bin/bash
# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
# build.sh FOLDER: makes a new FOLDER with everything that the session at the Surface needs (SoundCheck.app, zeros, the scripts, fit.py, and factory/ which reads the maker's values). On the Mac. It starts nothing.
set -e
here=$(cd "$(dirname "$0")" && pwd); to=${1:?FOLDER}; mkdir "$to"; app="$to/SoundCheck.app/Contents"; mkdir -p "$app/MacOS"
flags=(-O2 -Wall -Wextra -Werror -arch arm64 -mmacosx-version-min=26.0)
xcrun clang "${flags[@]}" -fobjc-arc "$here/SoundCheck.m" -framework AppKit -framework AVFoundation -framework CoreAudio -o "$app/MacOS/SoundCheck"
xcrun clang "${flags[@]}" "$here/zeros.c" -framework CoreAudio -framework CoreFoundation -o "$to/zeros"
cp "$here/Info.plist" "$app/"; cp "$here/sound.sh" "$here/voice.sh" "$here/fit.py" "$to/"
python3 -B "$here/../../drivers/audio/factory/build.py" "$to/factory" >/dev/null
codesign --force --sign - --timestamp=none "$to/SoundCheck.app" "$to/zeros" 2>/dev/null
codesign --verify "$to/SoundCheck.app" "$to/zeros"
# What starts programs there passes no arguments on.
for x in whole short listen compare "done"; do printf '#!/bin/bash\nexec bash "$(dirname "$0")/sound.sh" %s\n' "$x" > "$to/$x.sh"; done
for x in set old new read factory show keep forget; do printf '#!/bin/bash\nexec bash "$(dirname "$0")/voice.sh" %s\n' "$x" > "$to/$x.sh"; done
echo "$to"

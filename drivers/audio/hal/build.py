#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
"""Prepare a local SurfaceAudio.driver in a new directory. Never install it."""
import argparse
from pathlib import Path
import plistlib
import subprocess
import uuid


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output", type=Path, required=True, help="new build directory")
    args = parser.parse_args()
    here = Path(__file__).resolve().parent
    # Reuse the public HAL type from Guoguang eaa3489's Info.plist. Derive a
    # stable, non-device-specific factory identifier unique to this plugin.
    template = here.parents[2] / "third_party/snapdragon-hackintosh/stage1-kc/native-audio/hal/Info.plist"
    info = plistlib.loads(template.read_bytes())
    plugin_type, = info["CFPlugInTypes"]
    identifier = "org.surfacedarwin.audio.hal"
    factory = str(uuid.uuid5(uuid.NAMESPACE_DNS, identifier)).upper()
    info.update(CFBundleExecutable="SurfaceAudio", CFBundleName="SurfaceAudio",
                CFBundleIdentifier=identifier, CFPlugInFactories={factory: "SurfaceAudio_Create"},
                CFPlugInTypes={plugin_type: [factory]}, CFBundleVersion="4", CFBundleShortVersionString="1.3",
                # The plug-in's process may open nothing else of the kernel.
                AudioServerPlugIn_IOKitUserClients=["SurfaceAudioClient"])
    out = args.output.resolve()
    out.mkdir(parents=True, exist_ok=False)
    bundle = out / "SurfaceAudio.driver"
    contents = bundle / "Contents"
    binaries = contents / "MacOS"
    binaries.mkdir(parents=True)
    (contents / "Info.plist").write_bytes(plistlib.dumps(info))
    # Same target slices as native-audio/hal/build-hal-on-mac.sh, without the
    # remote builder, common output location or automatic overwrite.
    subprocess.run(["xcrun", "clang", "-std=gnu11", "-O2", "-Wall", "-Wextra", "-Werror",
                    "-bundle", "-arch", "arm64e", "-arch", "arm64",
                    "-mmacosx-version-min=14.0", "-framework", "CoreAudio",
                    "-framework", "CoreFoundation", "-framework", "IOKit",
                    str(here / "SurfaceAudioPlugIn.c"), "-o", str(binaries / "SurfaceAudio")],
                   check=True)
    subprocess.run(["codesign", "--sign", "-", "--timestamp=none", str(bundle)], check=True)
    print(bundle)


if __name__ == "__main__":
    main()

#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
"""build.py OUT VERSION: "Surface Camera.app" with the camera extension inside, in the new folder OUT, signed for this machine only. VERSION is
a whole number that has to rise with each build that replaces one. After Guoguang's cmio/build.sh (eaa3489). It installs nothing."""
import plistlib
import subprocess
import sys
import uuid
from pathlib import Path

HERE = Path(__file__).resolve().parent
APP, EXTENSION, GROUP = "org.surfacedarwin.camera", "org.surfacedarwin.camera.extension", "org.surfacedarwin.camera"


def main(out, version):
    out.mkdir(parents=True)
    app = out / "Surface Camera.app"
    inner = app / f"Contents/Library/SystemExtensions/{EXTENSION}.systemextension"
    for bundle in (app, inner):
        (bundle / "Contents/MacOS").mkdir(parents=True)
    common = {"CFBundleVersion": str(version), "CFBundleShortVersionString": f"0.{version}", "LSMinimumSystemVersion": "15.0"}
    (app / "Contents/Info.plist").write_bytes(plistlib.dumps({
        "CFBundleIdentifier": APP, "CFBundleName": "Surface Camera", "CFBundleExecutable": "SurfaceCamera", "CFBundlePackageType": "APPL",
        "LSUIElement": True, **common}))
    identifiers = {f"SurfaceCamera{lens}{kind}ID": str(uuid.uuid5(uuid.NAMESPACE_DNS, f"{EXTENSION}.{lens}.{kind}")).upper()
                   for lens in ("Front", "Rear") for kind in ("Device", "Stream")}
    (inner / "Contents/Info.plist").write_bytes(plistlib.dumps({
        "CFBundleIdentifier": EXTENSION, "CFBundleName": "Surface Camera", "CFBundleDisplayName": "Surface Camera", "CFBundleExecutable": EXTENSION,
        "CFBundlePackageType": "SYSX", "NSSystemExtensionUsageDescription": "The built-in cameras of the Surface for the apps that you allow to use them.",
        # The service's name must begin with one of the extension's groups (measured by Guoguang on 27.3).
        "CMIOExtension": {"CMIOExtensionMachServiceName": GROUP + ".service"}, **identifiers, **common}))
    cc = ["xcrun", "clang", "-arch", "arm64", "-mmacosx-version-min=15.0", "-O2", "-Wall", "-Wextra", "-Werror", "-fobjc-arc"]
    c = cc[:-1] + ["-std=gnu11", "-c"]
    objects = []
    for source in ("CameraClient.c", "SurfaceISP.c"):
        objects.append(str(out / (source + ".o")))
        subprocess.run(c + [str(HERE.parent / source), "-o", objects[-1]], check=True)
    subprocess.run(cc + ["-framework", "AppKit", "-framework", "SystemExtensions", str(HERE / "installer.m"), "-o", str(app / "Contents/MacOS/SurfaceCamera")], check=True)
    subprocess.run(cc + ["-Wno-unused-parameter"] + [x for name in ("Foundation", "CoreMediaIO", "CoreMedia", "CoreVideo", "CoreAudio", "IOKit") for x in ("-framework", name)]
                   + [str(HERE / "SurfaceCameraExtension.m"), *objects, "-o", str(inner / "Contents/MacOS" / EXTENSION)], check=True)
    group = {"com.apple.security.application-groups": [GROUP]}
    # The system's sandbox for camera extensions opens a driver to them only by its client's name.
    rights = {inner: {**group, "com.apple.security.app-sandbox": True, "com.apple.security.temporary-exception.iokit-user-client-class": ["SurfaceCameraClient"]},
              app: {**group, "com.apple.developer.system-extension.install": True}}
    for number, (bundle, entitlements) in enumerate(rights.items()):
        plist = out / f"rights{number}.plist"
        plist.write_bytes(plistlib.dumps(entitlements))
        subprocess.run(["codesign", "--force", "--sign", "-", "--timestamp=none", "--entitlements", str(plist), str(bundle)], check=True, stderr=subprocess.DEVNULL)
        plist.unlink()
    for path in objects:
        Path(path).unlink()
    subprocess.run(["codesign", "--verify", "--strict", "--deep", str(app)], check=True)
    print(app)


if __name__ == "__main__":
    main(Path(sys.argv[1]).resolve(), int(sys.argv[2]))

#!/bin/bash
# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
# Local, ad-hoc signed foreground app. The hardware-free check never initializes a radio.
set -eu
root="$(cd "$(dirname "$0")" && pwd)"
dst="${1:?pass a new local build directory}/Surface Bluetooth.app"
test ! -e "$dst"
mkdir -p "$dst/Contents/MacOS"
bin="$dst/Contents/MacOS/SurfaceBluetooth"
xcrun clang -target arm64-apple-macos15.0 -fobjc-arc -fblocks -Os -Wall -Werror \
    -Wno-deprecated-declarations -framework AppKit -framework CoreBluetooth \
    -framework IOBluetooth "$root/SurfaceBluetooth.m" -o "$bin"
python3 - "$dst/Contents/Info.plist" <<'PY'
import plistlib,sys
with open(sys.argv[1],"wb") as f:
    plistlib.dump(dict(CFBundleExecutable="SurfaceBluetooth",CFBundleName="Surface Bluetooth",
        CFBundleDisplayName="Surface Bluetooth",CFBundleIdentifier="org.surfacedarwin.bluetooth",
        CFBundlePackageType="APPL",CFBundleVersion="6",CFBundleShortVersionString="1.1",
        NSBluetoothAlwaysUsageDescription="搜索附近的蓝牙设备，只在你选择设备后请求配对或连接。",
        NSBluetoothPeripheralUsageDescription="查找和连接你选择的蓝牙设备。",
        NSHighResolutionCapable=True,LSMinimumSystemVersion="15.0"),f)
PY
codesign --force --sign - --timestamp=none "$dst"
codesign --verify --strict "$dst"
"$bin" --check-layout

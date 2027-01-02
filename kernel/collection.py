#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
"""Build the separate M5 RAM diagnostics and APFS desktop collections."""
import argparse
from hashlib import sha256
import json
import os
from pathlib import Path
import plistlib
import re
import runpy
import subprocess as sp
import sys
import tempfile
import time
from types import SimpleNamespace

from board import HERE, ROOT, WORK, profile
import kc


def gpu_firmware(header=None):
    directory = os.environ.get("SURFACE_M7_FIRMWARE")
    if not directory:
        return {}
    prepare = runpy.run_path(str(ROOT / "drivers/gpu/firmware.py"))["prepare"]
    return prepare(directory, header)

BUNDLE = "org.surfacedarwin.driver.SurfaceHost"
SAM = "org.surfacedarwin.driver.SurfaceSAM"
PLATFORM = "org.surfacedarwin.driver.SurfacePlatform"
# rc31: the tablet's devices, each a driver of its own. All but the platform's
# start with the disk's controller, in any order.
TABLET = {
    "SurfacePlatform": "platform/SurfacePlatform.cpp",
    "SurfaceSAM": "platform/sam/SurfaceSAM.cpp",
    "SurfaceBluetooth": "drivers/bluetooth/SurfaceBluetooth.cpp",
    "SurfaceTouch": "drivers/touch/SurfaceTouch.cpp",
    "SurfaceButtons": "drivers/buttons/SurfaceButtons.cpp",
    "SurfaceRadio": "drivers/wifi/SurfaceRadio.cpp",
    "SurfaceCPU": "drivers/cpu/SurfaceCPU.cpp",
    "SurfaceNVMe": "drivers/storage/SurfaceNVMe.cpp",
    "SurfaceOff": "platform/SurfaceOff.cpp",
    "SurfaceJournal": "diagnostics/SurfaceJournal.cpp",
    "SurfaceAudio": "drivers/audio/SurfaceAudio.cpp",      # 27.3-0.1.9: the audio processor, its sound and its sensors
    "SurfaceCamera": "drivers/camera/SurfaceCamera.cpp",
    "SurfaceVideo": "drivers/video/SurfaceVideo.cpp",      # 27.3-0.3.1
    "SurfaceNpu": "drivers/npu/SurfaceNpu.cpp",
    "SurfaceUSB4": "drivers/usb4/SurfaceUSB4.cpp",         # the plugs, and disks behind USB4 and Thunderbolt
}
# The parts of a driver that are C, compiled for themselves.
UPSTREAM = "third_party/snapdragon-hackintosh/stage1-kc/"
PARTS = {
    "SurfaceAudio": [UPSTREAM + "native-display/" + name + ".c" for name in ("QcomMdt", "QcomSmem", "QcomSmp2p", "QcomGlink", "QcomRpmh", "QcomQrtr", "X1EFastRpcCore")]
                    + [UPSTREAM + "native-audio/X1EGpr.c", "drivers/audio/SurfaceReach.c", "drivers/audio/Codec.cpp"],
    "SurfacePlatform": [UPSTREAM + "native-display/QcomRpmh.c"],
    "SurfaceCPU": [UPSTREAM + "native-display/QcomRpmh.c"],
    "SurfaceCamera": [UPSTREAM + "native-display/QcomRpmh.c", "drivers/touch/i2c-hid/geni-i2c.c"],
    "SurfaceNpu": [UPSTREAM + "native-display/" + name + ".c" for name in ("QcomMdt", "QcomSmem", "QcomSmp2p", "QcomGlink", "QcomRpmh")] + ["drivers/npu/Wishes.c", UPSTREAM + "native-cdsp/X1ECdspCore.c"],
    "SurfaceVideo": [UPSTREAM + "native-display/QcomMdt.c", UPSTREAM + "native-display/QcomRpmh.c", UPSTREAM + "native-video/X1EVpu33Hfi.c"],
    "SurfaceUSB4": [UPSTREAM + "native-display/QcomSmem.c", UPSTREAM + "native-display/QcomGlink.c"],
}
# 27.3-0.1.6: the driver of the internal disk also runs in the emulator, on tests/storage/VirtBoard.h, so that a whole macOS can be copied
# to such a disk and started from it (tests/system/run_internal.py).
# 27.3-0.1.7: and the one that switches off, for the emulator's firmware does it by the same call.
VIRT = ("SurfaceNVMe", "SurfaceOff")
DISK_FILES = "SurfaceNVMe.cpp NvmeDisk.h NvmeStream.h NvmeArea.h DiskRequest.h DiskLanes.h DiskNap.h LastWords.h"
TABLET_BUNDLES = tuple("org.surfacedarwin.driver." + unit for unit in TABLET)
DISPLAY = "org.surfacedarwin.driver.SurfaceDisplay"
AES = "org.surfacedarwin.driver.SurfaceVirtualAES"
AES_COMPAT = "com.x1e.driver.SoftwareAES"
AES_EAN = "com.x1e.driver.EAN"
AES_SOURCE = ROOT / "drivers/crypto/X1ESoftwareAES.cpp"
CPU_METAL = "com.x1e.driver.CpuMetal"
ETHERNET = "com.x1e.driver.Ethernet"
WIFI = "com.x1e.driver.Wifi"
ATH_PIN = "61c3fac122ccfdc54c4adc70eae93c545918928c"
UNITS = {
    "SurfaceHost": "drivers/usb/SurfaceHost.cpp",
    "SurfaceDisplay": "drivers/display/SurfaceDisplay.cpp",
    "SurfaceVirtualAES": "drivers/crypto/SurfaceVirtualAES.cpp",
}
DESKTOP_DRIVERS = {
    "X1ESoftwareAES": AES_SOURCE,
    "X1EEAN": ROOT / "drivers/crypto/X1EEAN.cpp",
    "X1ECpuMetal": ROOT / "drivers/gpu/X1ECpuMetal.cpp",
    "X1EEthernet": ROOT / "drivers/wifi/X1EEthernet.cpp",
}
ROOTS = kc.ROOTS + (HERE / "keep.txt").read_text().split()
# Original providers for the installed macOS guest only. Include their
# unmodified dependencies, without declaring devices the board lacks.
VM_SERVICES = ["com.apple.driver." + name for name in
               ("AppleVPKeyStore", "AppleVPCredentialManager", "AppleS8000AES")]
SOURCE = kc.WORK / "kc27.bin"
KERNEL = WORK / "kernel-surface-m5.macho"
DESKTOP = WORK / "26C60"
DESKTOP_KERNEL = DESKTOP / KERNEL.name
DESKTOP_SOURCE = ROOT / "build/26C60/kc-26C60-vma2.bin"
DESKTOP_PIN = "96d4d0ca6f528aebf92d6ed4cd6c0abce454d044f85d0c89cb117187ff771c3c"
NET_HEADERS = ROOT / "build/IONetworkingFamily-188"
NET_PIN = "bb910e2b458939f6b1f53c0fa6907f258b431ea4"


TURNIP_STAMP = ROOT / "build/surface-m7/turnipmetal/stamp.json"


def turnip_stamp():
    """27.3-0.0.16: what the GPU's core (drivers/gpu/turnip) is built from. drivers/gpu/turnip/build.py leaves the stamp of its two
    upstream trees beside them where the collection is built, and alone on the Mac that checks the collection's record."""
    if not TURNIP_STAMP.is_file():
        raise ValueError("TurnipMetal's sources are missing: python3 drivers/gpu/turnip/build.py sources")
    return TURNIP_STAMP


def turnip():
    """The module that compiles the GPU's core where the collection is built."""
    turnip_stamp()
    sys.path.insert(0, str(ROOT / "drivers/gpu/turnip"))
    try:
        import kernel_objects
    finally:
        sys.path.pop(0)
    if not all((ROOT / tree).is_dir() for tree in kernel_objects.TREES):
        raise ValueError("the stamp of TurnipMetal's trees is here without them")
    return kernel_objects


INCLUDE = re.compile(r'^[ \t]*#[ \t]*(?:include|import)[ \t]+"([^"\n]+)"', re.M)


def included(names, root=ROOT, leave=()):
    """Every file of the repository that the files NAMES include with quotes, and what those include, and so on; without NAMES themselves. Names are paths from ROOT. What is
    not there (made by the build, or a header of the kernel's) is passed over, and so is what lies below one of the folders LEAVE. Conditions are not looked at: better one file too many."""
    found, ahead, root = set(), list(names), Path(root).resolve()
    known = set(ahead)
    while ahead:
        path = root / ahead.pop()
        if path.suffix not in (".c", ".cpp", ".h", ".hpp", ".inc", ".m", ".mm") or not path.is_file():
            continue
        for name in INCLUDE.findall(path.read_text(errors="replace")):
            other = (path.parent / name).resolve()
            if other.is_file() and other.is_relative_to(root):
                name = other.relative_to(root).as_posix()
                if name not in known and not name.startswith(tuple(leave)):
                    known.add(name)
                    found.add(name)
                    ahead.append(name)
    return sorted(found)


def inputs(port, aes_probe=False, aes_compat=False, *, display=False, desktop=False, sam=False):
    if aes_probe and aes_compat:
        raise ValueError("choose one AES profile")
    if (aes_probe or aes_compat) and port != 2:
        raise ValueError("AES profiles require QEMU")
    # Every name is a path from the repository's root.
    def add(folder, listed):
        names.extend(folder + "/" + name for name in listed.split())

    names = []
    add("drivers/usb", "SurfaceHost.cpp SurfaceUSB.h")
    add("platform", "Timeline.h")
    add("kernel", "keep.txt collection.py board.py")
    if port >= 2:
        add("drivers/usb", "VirtInput.inc")
    if display:
        if (port != 2 and not (desktop and port == 3)) or aes_probe or aes_compat:
            raise ValueError("GOP display requires the standard virtual APFS guest")
        add("drivers/display", "SurfaceDisplay.cpp SurfaceScanout.h IOMobileFramebufferABI.h")
        add("boot", "SurfaceWindow.h")
    if desktop:
        if port not in (2, 3) or not display or aes_probe or aes_compat:
            raise ValueError("26C60 desktop requires a boot storage controller and GOP")
        add("kernel", "desktop-drivers.json kc-keep-x1e.txt kc_build_x1e.py kc_layout_x1e.py")
        add("drivers/crypto", "X1ESoftwareAES.cpp IOAESAcceleratorABI.h X1EBlockModes.hpp X1EEAN.cpp")
        add("drivers/gpu", "X1ECpuMetal.cpp")
        add("drivers/wifi", "X1EEthernet.cpp X1EWifiEthernet.h X1EWifiQuality.h WifiAwdlIoucRing.h")
    if desktop and port == 2:
        add("drivers/storage", DISK_FILES)
        add("drivers/wifi", "WifiSmmu.h")
        add("platform", "Shared.h InputSign.h ScreenShare.h RailVotes.h Platform.h Evidence.h DataNote.h DataVolume.h Version.h version.py SurfaceOff.cpp Watch.h EndNow.h SleepHold.h")
        add("platform/handoff", "WifiRam.h PowerOff.h")
        add("tests/storage", "VirtBoard.h")
    if port == 3:
        add("drivers/storage", "StorageMapper.inc")
        add("drivers/usb", "Stream.h Dma.h Resume.h InputHub.inc EndpointZero.h X1EHubResume.hpp UsbPace.h UsbRest.h UsbSupply.h UsbWishes.h UsbRestDriver.h")
    if sam:
        if not desktop or port != 3:
            raise ValueError("SAM is only for the physical desktop")
        add("platform", "Window.h QuietPace.h PaceSwitch.h LineTrust.h LineWake.h WakeLine.h Aoss.h X1EPlatformShared.h MoreMemory.h MoreBoard.h TableNeighbours.h SurfacePlatform.cpp SurfaceOff.cpp Watch.h EndNow.h SleepHold.h Platform.h ClockVotes.h DataVolume.h DataNote.h LogStore.h PmicRead.h PmicBus.h PowerLog.h Shared.h RailVotes.h Tsens.h Evidence.h Timeline.h Version.h version.py")
        add("platform/acpi", "SamAcpi.h TabletAcpi.h")
        add("platform/handoff", "ProbeRecord.h ProbePath.h ProbeFile.h ProbeEfi.h ProbeKernel.h ExactWindow.h WifiRam.h WifiReserve.h WifiHandoff.h PowerOff.h")
        add("platform/sam", "SurfaceSAM.cpp Sam.h Cover.h Uart.h UartKernel.h SerialPace.h")
        add("drivers/battery", "SleepLook.h ChargeLimit.h ChargeDesk.h SmcKeys.h AppleSmcABI.h SurfaceSMC.h")
        add("drivers/cover", "CoverDevice.h CoverMail.h")
        add("platform/smmu", "WifiStage2.h")
        add("boot", "SamBoot.h patches/surface-sam/0001-sam-evidence.patch")
        add("diagnostics", "Journal.h SurfaceJournal.cpp")
        add("platform", "HardBoard.h SecureCall.h DataFile.h PowerVote.h smmu/AppsStream.h")
        add("drivers/audio", "SurfaceAudio.cpp CacheShare.h SoundEngine.h SoundPace.h SoundRing.h SoundVoice.h AudioAbi.h AdspStart.h AdspLink.h Codec.h Codec.cpp CodecRegisters.h SurfaceReach.h SurfaceReach.c")
        add("drivers/camera", "SurfaceCamera.cpp CameraAbi.h CameraTake.h CameraPath.h CameraBoard.h")
        add("drivers/video", "SurfaceVideo.cpp DecodePace.h DeepEncoder.h HeldSurfaces.h PictureCopy.h VideoEngine.h VideoPower.h VideoRoom.h VideoStart.h VideoTalk.h patches/0001-x1evideoparavirt-the-video-process-of-safari.patch "
            "patches/0002-x1evpu33decoder-sixteen-films.patch patches/0003-x1evideoparavirt-wide-films-and-a-full-queue.patch "
            "patches/0004-x1evpu33decoder-memory-without-the-lock.patch patches/0005-x1evpu33decoder-nobody-waits-with-the-lock.patch "
            "patches/0006-x1evpu33decoder-a-damaged-part-has-an-answer.patch patches/0007-x1evideoparavirt-ten-bits.patch "
            "patches/0008-x1evpu33decoder-all-have-heard-of-the-failure.patch patches/0009-x1evpu33decoder-a-picture-is-looked-for-when-it-is-due.patch")
        add("drivers/npu", "SurfaceNpu.cpp NpuStart.h NpuLink.h NpuCalls.h NpuSession.h NpuListener.h NpuBoard.h NpuDoor.h Wishes.c AneQueue.h AneBoard.h AneDoor.h")
        add("third_party/snapdragon-hackintosh/stage1-kc/native-cdsp", "X1ECdspCore.c X1ECdspCore.h X1ECdspAbi.h")
        add("drivers/usb4", "SurfaceUSB4.cpp Cable.h CableDisk.h Usb4Trial.h Usb4Link.h Usb4Disk.h Usb4Pcie.h TunnelBoard.h Usb4Router.h Usb4Phy.h Usb4Ports.h PlugLink.h Screen.h ScreenLink.h")
        add("third_party/snapdragon-hackintosh/stage1-kc/native-display", "X1ETypecDp.h X1EPanPort.h")
        add("third_party/snapdragon-hackintosh/stage1-kc/native-usb4", "X1EUsb4Drom.h X1EUsb4Identity.h X1EUsb4Tlmm.h X1EUsb4Nhi.h X1EUsb4NhiRuntime.h X1EUsb4Root.h X1EUsb4Ctl.h "
            "X1EUsb4Downstream.h X1EUsb4XDomain.h X1EUsb4Ip.h X1EUsb4NhiDataRing.h")
        add("third_party/snapdragon-hackintosh/stage1-kc/native-video", "X1EVpu33Hfi.c X1EVpu33Hfi.h X1EVpu33Decoder.h X1EVpu33DecFixture.h X1EVideoParavirt.h X1EVideoParavirtAbi.h")
        add("drivers/sensors", "SensorHost.h SensorFiles.h SensorStream.h LightSensor.h MotionSensors.h MotionReport.h MotionDevice.h Posture.h")
        add("third_party/snapdragon-hackintosh/stage1-kc/native-display", "QcomMdt.c QcomMdt.h QcomSmem.c QcomSmem.h QcomSmp2p.c QcomSmp2p.h QcomGlink.c QcomGlink.h "
            "QcomRpmh.c QcomRpmh.h QcomQrtr.c QcomQrtr.h QcomScm.h X1EFastRpcCore.c X1EFastRpcCore.h X1EQrtrProbe.h X1ESensors.h X1EAmbientLight.h X1EUcsi.h")
        add("third_party/snapdragon-hackintosh/stage1-kc/native-audio", "X1EGpr.c X1EGpr.h X1EAudioReach.c X1EAudioReach.h")
        add("third_party/snapdragon-hackintosh/stage1-kc/native-display", "QcomQmp.c QcomQmp.h")
        add("drivers/battery", "X1EBatteryPolicy.h Charge.h")
        add("drivers/buttons", "SurfaceButtons.cpp Buttons.h")
        add("drivers/cpu", "BackWork.h IdleClock.h QuietNote.h SurfaceCPU.cpp Scmi.h CorePick.h CpuScale.h HeatNote.h MemoryClock.h MemoryVote.h")
        add("drivers/storage", DISK_FILES + " DiskBoard.h DiskBoot.h")
        add("drivers/bluetooth", "SurfaceBluetooth.cpp BluetoothIdentity.h Bluetooth.h BluetoothDriver.h BluetoothService.h BluetoothDiscovery.h BluetoothSpeed.h BluetoothLine.h "
            "X1EBtTty.c X1EBtTty.h X1EBtH4.c X1EBtH4.h")
        add("drivers/display", "SurfacePanel.cpp SurfacePanel.h DisplayStats.h Panel.h PanelDriver.h DisplayMap.h X1EBacklight.h PanelLight.h X1EEdpAux.h PanelColor.h X1EDpuPcc.h")
        add("drivers/sensors", "Sensor.h X1EAdspSurvey.h")
        add("drivers/touch", "SurfaceTouch.cpp Touch.h Gestures.h TouchPace.h TouchPin.h TouchPower.h TouchRest.h TouchDriver.h")
        add("drivers/touch/i2c-hid", "include/IOKit/hid/IOHIDPrivateKeys.h geni-i2c.c geni-i2c.h "
            "hid-rdesc.c hid-rdesc.h i2c-hid.c i2c-hid.h touch-native.h")
        add("drivers/wifi", "SurfaceRadio.cpp Radio.h WifiBoot.h WifiRange.h WifiBoard.h WifiSmmu.h WifiPrivate.h WifiMhi.h MhiPort.h "
            "WifiTrace.h WifiScanBridge.h RadioRest.h RadioWatch.h WifiNotice.h WifiCountry.h WifiLink.h WifiScanCacheNotify.h build-ath12k-objs.py ath12k_awdl_restart.py surface_mhi.py surface_mhi_port.h "
            "X1EWifi.cpp X1EApple80211.cpp X1EWifiAwdl.cpp X1EWifiAwdl.h WifiScan.h WifiScanPolicy.h WifiScanResult.h "
            "patches/Ath12kWifi-x1e-overlay.patch patches/Ath12kWifi-awdl-ba-deadline.patch "
            "patches/Ath12kWifi-awdl-ba-session.patch")
    if aes_probe:
        add("drivers/crypto", "SurfaceVirtualAES.cpp IOAESAcceleratorABI.h")
    if aes_compat:
        add("drivers/crypto", "X1ESoftwareAES.cpp IOAESAcceleratorABI.h X1EBlockModes.hpp")
    result = {name: kc.digest(ROOT / name) for name in names}
    if sam:
        result["Ath12kWifi"] = ATH_PIN
        firmware = gpu_firmware()
        if firmware:
            result.update(firmware)
            for folder, listed in (("platform/acpi", "AdrenoProbe.h"),
                                   ("drivers/gpu", "GpuBoot.h GpuMemory.h GpuProtocol.h GpuTrial.h GpuDriver.h GpuScale.h GpuEase.h "
                                    "GpuLadder.h RingTrial.h LineTrial.h GpuRegisters.h ScanStore.h SurfaceGPU.cpp SurfaceGPU.h Broker.h FrameClient.h firmware.py"),
                                   ("drivers/gpu/turnip", "SurfaceTurnip.cpp SurfaceTurnip.h Doze.h RingChecks.h X285Lists.h kernel_objects.py"),
                                   ("drivers/display", "CursorLayer.h DisplayEngine.h DisplayDomain.h DisplayBoard.h PanelClock.h PanelRate.h PanelStill.h PanelFollow.h FollowProof.h FollowNote.h RateDriver.h ScreenHead.h ScreenPipe.h")):
                for name in listed.split():
                    result[folder + "/" + name] = kc.digest(ROOT / folder / name)
            result["turnip-trees"] = kc.digest(turnip_stamp())
        # The lists above are written by hand, and a new header was forgotten more than once (twelve were missing in 27.3-1.0.12). What the emulator alone uses does not make the
        # Surface's collection an old one.
        for name in included([n for n in result if (ROOT / n).is_file()], leave=("tests/",)):
            result[name] = kc.digest(ROOT / name)
    if desktop:
        result["desktop-identity"] = kc.digest(DESKTOP / "machine.env")
        result["network-headers"] = NET_PIN
    return result


def input_device_slot(header, slots):
    # Use the same host-device factory declaration as the native X1E bridge.
    opaque = "virtual void opaque299_340410();"
    factory = "__ZN22AppleUSBHostController21createIOUSBHostDeviceE31tInternalUSBHostConnectionSpeedtj"
    if slots[299][2] != factory or header.count(opaque) != 1:
        raise ValueError("unexpected xHCI host-device factory")
    return header.replace(opaque, "virtual IOUSBHostDevice *opaque299_226219(unsigned int, unsigned short, unsigned int);")


def doorbell_slot(header, slots):
    # The method with its two arguments, so that SurfaceXHCI can hear it (drivers/usb/UsbPace.h). The number in the name makes the signature of the slot's calls.
    opaque = "virtual void opaque398_178090();"
    if slots[398][1:] != ["0xed5", "__ZN12AppleUSBXHCI12ringDoorbellEjj"] or header.count(opaque) != 1:
        raise ValueError("unexpected xHCI doorbell")
    return header.replace(opaque, "virtual unsigned long long opaque398_101095(unsigned int, unsigned int);")


def xhci_header(tmp, *, input_hub=False):
    repo = ROOT / "refs/lenzhang_UniXNU-xiaomipad8pro"
    revision = "223b22cc92e5acff648c715b906cb41df5c450a1"
    generator, abi = tmp/"xhci-abi.py", tmp/"abi.json"
    for dest, rel in [(generator, "tooling/k27/xhci-abi.py"),
                      (abi, "data/usb-xhci/abi-26C5035r-mac17j.json")]:
        dest.write_bytes(sp.check_output(["git","-C",repo,"show",revision+":"+rel]))
    sp.run([sys.executable,"-I",generator,"header","--abi",abi,"--out",tmp],check=True)
    slots = json.loads(abi.read_text())["slots"]
    if len(slots) != 427:
        raise ValueError("wrong xHCI ABI")
    header = tmp/"OriginalUsbXhciABI.h"
    text = doorbell_slot(header.read_text(), slots)
    header.write_text(input_device_slot(text, slots) if input_hub else text)
    return slots


def resolve_slots(obj, slots):
    # Resolve the generated declaration names only in our own object. The
    # fileset linker checks the inherited targets against the pinned vma2 KC.
    inherited = {}
    for _,_,symbol in slots:
        for prefix in ("__ZN","__ZNK"):
            base = prefix+"22AppleUSBHostController"
            if symbol.startswith(base):
                inherited[prefix+"12AppleUSBXHCI"+symbol[len(base):]] = symbol
    changes = []
    for name in sp.check_output(["llvm-nm","-u",obj],text=True).split():
        match = re.search(r"opaque(\d+)_",name)
        if match:
            changes.append((name,slots[int(match[1])][2]))
        elif name in inherited:
            changes.append((name,inherited[name]))
    pairs = obj.with_suffix(".map")
    pairs.write_text("".join(f"{old} {new}\n" for old,new in changes))
    sp.run(["llvm-objcopy","--redefine-syms="+str(pairs),obj],check=True)


def compile_object(path, port, unit, source=None, *, desktop=False, input_hub=False, tablet=False):
    if unit in TABLET:
        if not desktop or not (port == 3 or (port == 2 and unit in VIRT)) or source is not None:
            raise ValueError("invalid SAM build")
        source = ROOT / TABLET[unit]
    elif source is not None:
        if desktop:
            if port not in (2, 3) or DESKTOP_DRIVERS.get(unit) != source:
                raise ValueError("unexpected upstream desktop source")
        elif port != 2 or source != AES_SOURCE or unit != "X1ESoftwareAES":
            raise ValueError("upstream AES source is for the QEMU compatibility profile only")
    # Use the flags from this precise k27 build, not a host SDK or a saved argv.
    kernel = DESKTOP_KERNEL if desktop else KERNEL
    recipe = kernel.parent / "kernel-el2/obj/DEVELOPMENT_ARM64_BCM2837/iokit/DEVELOPMENT/IOPlatformExpert.cpo.json"
    obj = path / (unit+".o")
    record, cmd = object_recipe(recipe, source if source is not None else ROOT / UNITS[unit])
    cmd.extend(["-o", str(obj), "-Wall", "-Werror", "-Wno-unused-parameter",
                "-Wno-deprecated-declarations", "-Wno-missing-designated-field-initializers",
                "-Wno-c99-designator", "-Wno-reorder-init-list", "-Wno-deprecated-enum-enum-conversion",
                "-Wno-unused-private-field", "-Wno-deprecated-volatile", f"-DM5_PORT={port}"])
    if unit == "SurfaceHost" and port >= 2:
        slots = xhci_header(path, input_hub=input_hub)
        if input_hub:
            # Without USBDriverKit the SDK silently inherits IOService::Dispatch
            # instead of IOUSBHostDevice::Dispatch (slot 12 on 26C60).
            if not (WORK / "headers/USBDriverKit/IOUSBHostDevice.h").is_file():
                raise ValueError("refresh the local kernel SDK using export-headers.sh")
            cmd.append("-DM5_INPUT_HUB=1")
            if desktop:
                cmd.extend(["-DM5_INPUT_FLOOR=1", "-DM5_INPUT_EP0=1"])
        cmd.extend(["-I",str(path),"-isystem",str(WORK/"headers")])
    if unit == "X1ECpuMetal" and tablet and gpu_firmware():
        cmd.extend(["-DSURFACE_M7_PLUGIN=1", "-isystem", str(WORK / "headers")])
    if unit in TABLET and unit != "SurfacePlatform":
        cmd.extend(["-I", str(ROOT / "drivers/touch/i2c-hid/include"),
                    "-isystem", str(WORK / "headers")])
    if unit == "SurfaceVideo":
        # The bridge to VideoToolbox and the decoder are upstream's with our patches; the copies are only for this build.
        for name in ("X1EVideoParavirt.h", "X1EVideoParavirtAbi.h", "X1EVpu33Decoder.h", "X1EVpu33DecFixture.h"):
            (path / name).write_bytes((ROOT / UPSTREAM / "native-video" / name).read_bytes())
        for change in sorted((ROOT / "drivers/video/patches").glob("*.patch")):
            sp.run(["patch", "-s", "-F", "0", "-p1", "-d", str(path), "-i", str(change)], check=True)
        cmd.extend(["-I", str(path)])
    if tablet:
        if unit not in ("SurfaceDisplay", "X1EEthernet", "X1ECpuMetal") or not desktop or port != 3:
            raise ValueError("tablet driver on unsupported profile")
        cmd.append("-DM6_TABLET=1" if unit == "SurfaceDisplay" else "-DSURFACE_2076=1")
        if unit == "SurfaceDisplay" and gpu_firmware(path / "GpuImages.h"):
            cmd.extend(["-DSURFACE_M7=1", "-I", str(path), "-isystem", str(WORK / "headers")])
    if unit == "SurfaceDisplay" and desktop:
        cmd.append("-DX1E_IOMFB_26C60=1")
    if unit == "X1EEthernet":
        # Reuse the original pre-radio en0 and its per-installation MAC.
        # Its packets are dropped until the original Wi-Fi driver attaches.
        fields = dict(line.split("=", 1) for line in (DESKTOP / "machine.env").read_text().splitlines())
        prefix = bytes.fromhex(fields["X1E_MAC_PREFIX"].replace(":", ""))
        if len(prefix) != 4 or prefix[0] & 3 != 2:
            raise ValueError("invalid locally administered MAC prefix")
        if sp.check_output(["git", "-C", NET_HEADERS, "rev-parse", "HEAD"], text=True).strip() != NET_PIN:
            raise ValueError("expected IONetworkingFamily-188 headers")
        include = path / "inc-net/IOKit"
        include.mkdir(parents=True)
        (include / "network").symlink_to(NET_HEADERS, target_is_directory=True)
        cmd.extend(["-I", str(include.parent), "-isystem", str(WORK / "headers"),
                    "-DX1E_LAA_PREFIX=" + ",".join(f"0x{value:02x}" for value in prefix)])
    sp.run(cmd, cwd=record["directory"], check=True)
    if unit == "SurfaceHost" and port >= 2:
        resolve_slots(obj,slots)
    objects = [str(obj)]
    if unit == "SurfaceDisplay" and tablet:
        # Two more parts of the display's extension: the panel, and the GPU's
        # service, which shares the Broker with the display.
        for part, name in (("drivers/display/SurfacePanel.cpp", "SurfacePanel"), ("drivers/gpu/SurfaceGPU.cpp", "SurfaceGPU")):
            if name == "SurfaceGPU" and "-DSURFACE_M7=1" not in cmd:
                continue
            other = {str(ROOT / UNITS[unit]): str(ROOT / part), str(obj): str(path / (name + ".o"))}
            if any(cmd.count(arg) != 1 for arg in other):
                raise ValueError("unexpected compiler command of the display driver")
            sp.run([other.get(arg, arg) for arg in cmd], cwd=record["directory"], check=True)
            objects.append(str(path / (name + ".o")))
        if "-DSURFACE_M7=1" in cmd:
            # Upstream's core and rings, and what starts them, as more parts of the same extension.
            module = turnip()
            objects.extend(str(o) for o in module.compile(*(ROOT / tree for tree in module.TREES), path / "turnip"))
    if unit == "SurfaceBluetooth":
        c_recipe = recipe.parents[2] / "bsd/DEVELOPMENT/tty.o.json"
        for front in ("X1EBtTty", "X1EBtH4"):
            src = ROOT / "drivers/bluetooth" / (front + ".c")
            rec, args = object_recipe(c_recipe, src)
            dest = str(path / (front + ".o"))
            sp.run(args + ["-o", dest, "-DSURFACE_2076=1", "-Wall", "-Werror", "-Wno-unused-parameter"],
                   cwd=rec["directory"], check=True)
            objects.append(dest)
    for part in PARTS.get(unit, []):
        src, dest = ROOT / part, str(path / (Path(part).stem + ".o"))
        if src.suffix == ".cpp":
            sp.run([str(src) if arg == str(source) else dest if arg == str(obj) else arg for arg in cmd], cwd=record["directory"], check=True)
        else:
            rec, args = object_recipe(recipe.parents[2] / "bsd/DEVELOPMENT/tty.o.json", src)
            sp.run(args + ["-o", dest, "-Wall", "-Werror", "-Wno-unused-parameter"], cwd=rec["directory"], check=True)
        objects.append(dest)
    (path / "objects.json").write_text(json.dumps(objects))


def object_recipe(recipe, source):
    record = json.JSONDecoder().raw_decode(recipe.read_text())[0]
    cmd = []
    it = iter(record["arguments"])
    for arg in it:
        if arg in ("-o", "-MF", "-MJ", "-MT", "-MQ"):
            next(it)
        elif arg == "-Xclang":
            value = next(it)
            if not value.startswith("-W"):
                cmd.extend([arg, value])
        elif arg == record["file"]:
            cmd.append(str(source))
        elif not (arg in ("-MD", "-MMD", "-MP", "-g", "-DBUILT_LTO=1") or arg.startswith(("-W", "-flto"))):   # drivers are machine code at once
            cmd.append(arg)
    if cmd.count(str(source)) != 1:
        raise ValueError("unexpected kernel compile recipe")
    return record, cmd


def compile_aes(path, compat=False):
    path.mkdir()
    if compat:
        # Reuse the repository's upstream source and metadata, without EAN.
        name, bundle, entry = "X1ESoftwareAES", AES_COMPAT, "_x1e_native_aes"
        compile_object(path, 2, name, source=AES_SOURCE)
    else:
        name, bundle, entry = "SurfaceVirtualAES", AES, "_surface_aes"
        compile_object(path, 2, name)
    libraries = {"com.apple.kpi." + k: "18.0.0" for k in
                 ("bsd", "iokit", "libkern", "mach", "private", "unsupported")}
    family = "com.apple.iokit.IOCryptoAcceleratorFamily"
    libraries[family] = "1.0.0"
    spec = path / "aes.json"
    spec.write_text(json.dumps({
        "name": name, "bundle": bundle, "version": "1.0.0",
        "objects": str(path / "objects.json"), "libraries": libraries,
        "start": entry + "_start", "stop": entry + "_stop",
        "personalities": {name: {"CFBundleIdentifier": bundle, "IOClass": name,
            "IOProviderClass": "IOResources", "IOResourceMatch": "IOBSD",
            "IOMatchCategory": name, "IOProbeScore": 1000}},
        "vtable": {"class": name, "base": "IOAESAccelerator", "base_kext": family,
                   "slots": 285, "ignore_slots": [16]},
    }))
    return spec


def compile_display(path, port=2, *, desktop=False, tablet=False):
    path.mkdir()
    compile_object(path, port, "SurfaceDisplay", desktop=desktop, tablet=tablet)
    family = "com.apple.iokit.IOMobileGraphicsFamily"
    libraries = {"com.apple.kpi." + name: "18.0.0" for name in
                 ("bsd", "iokit", "libkern", "mach", "private", "unsupported")}
    libraries.update({family: "1.0.0", "com.apple.iokit.IOAVFamily": "1.0.0",
                      "com.apple.iokit.IOSurface": "1.0"})
    spec = path / "display.json"
    services = {}
    if (path / "SurfaceGPU.o").exists():
        services["SurfaceGPU"] = {"CFBundleIdentifier": DISPLAY, "IOClass": "SurfaceGPU",
                                  "IOProviderClass": "IOResources", "IOResourceMatch": "IOBSD",
                                  "IOMatchCategory": "SurfaceGPU"}
    spec.write_text(json.dumps({
        "name": "SurfaceDisplay", "bundle": DISPLAY, "version": "1.0.0",
        "objects": str(path / "objects.json"), "libraries": libraries,
        "start": "_surface_display_start", "stop": "_surface_display_stop",
        "personalities": {
            "SurfaceGOP": {"CFBundleIdentifier": DISPLAY, "IOClass": "AppleParavirtGPU",
                           "IOProviderClass": "IOPlatformDevice",
                           "IONameMatch": "paravirtualizedgraphics,gpu"},
            "SurfaceDisplay": {"CFBundleIdentifier": DISPLAY, "IOClass": "AppleParavirtDisplay",
                               "IOProviderClass": "AppleParavirtGPU"}, **services},
        "vtable": {"class": "SurfaceDisplay", "base": "IOMobileFramebufferLegacy",
                   "base_kext": family, "slots": 483, "ignore_slots": [16]}}))
    return spec


def compile_bridge(path, port, *, desktop=False, desktop_input=False):
    if desktop_input and (not desktop or port != 3):
        raise ValueError("desktop input requires Surface boot storage")
    input_hub = port == 3 and (not desktop or desktop_input)
    compile_object(path, port, "SurfaceHost", desktop=desktop, input_hub=input_hub)
    personalities = {"SurfaceHost": {
        "IOClass": "SurfaceHost", "CFBundleIdentifier": BUNDLE,
        "IOResourceMatch": "IOBSD", "IOMatchCategory": "SurfaceHost", "IOProviderClass": "IOResources"}}
    if input_hub:
        personalities["SurfaceInputHost"] = {
            "IOClass": "SurfaceHost", "CFBundleIdentifier": BUNDLE,
            "IOResourceMatch": "SurfaceM5URS0", "IOMatchCategory": "SurfaceInputHost",
            "IOProviderClass": "IOResources", "SurfaceUSBPort": 1}
        if desktop_input:
            personalities["SurfaceInputHost"]["SurfaceDesktopInput"] = True
    overrides = []
    if port >= 2:
        personalities["SurfaceXHCI"] = {
            "IOClass": "SurfaceXHCI", "IOProviderClass": "SurfaceHost",
            "CFBundleIdentifier": BUNDLE, "IOProbeScore": 1000}
        for protocol in (1, 2):
            personalities[f"SurfaceBootHID{protocol}"] = {
                "IOClass": "IOUSBHostHIDDevice", "IOProviderClass": "IOUSBHostInterface",
                "CFBundleIdentifier": "com.apple.driver.usb.IOUSBHostHIDDevice",
                "bInterfaceClass": 3, "bInterfaceSubClass": 1, "bInterfaceProtocol": protocol,
                "HIDDefaultBehavior": "", "IOProbeScore": 10000}
            usage = 6 if protocol == 1 else 2
            personalities[f"SurfaceHIDEvent{protocol}"] = {
                "IOClass": "IOHIDEventDriver", "IOProviderClass": "IOHIDInterface",
                "CFBundleIdentifier": "com.apple.iokit.IOHIDFamily",
                "IOParentMatch": {"IOProviderClass": "IOUSBHostHIDDevice"},
                "DeviceUsagePairs": [{"DeviceUsagePage": 1, "DeviceUsage": usage}],
                "HIDDefaultBehavior": "", "IOProbeScore": 1000}
        overrides.append({"class":"SurfaceXHCI","base":"AppleUSBXHCI",
             "base_kext":"com.apple.driver.usb.AppleUSBXHCI","slots":427,"ignore_slots":[16]})
        if input_hub:
            overrides.append({"class":"SurfaceHubDevice","base":"IOUSBHostDevice",
                 "base_kext":"com.apple.iokit.IOUSBHostFamily","slots":420,"ignore_slots":[16]})
    deps = {"com.apple.kpi." + name: "18.0.0" for name in
            ("bsd", "iokit", "libkern", "mach", "private", "unsupported")}
    deps["com.apple.driver.usb.AppleUSBXHCI"] = "1.2"
    # IOUSBHostFamily is already required by AppleUSBXHCI. Listing it a
    # second time for private lookup makes inherited methods ambiguous.
    spec = path / "host.json"
    spec.write_text(json.dumps({"name": "SurfaceHost", "bundle": BUNDLE, "version": "1.0.0",
        "objects": str(path / "objects.json"), "start": "_surface_host_start",
        "stop": "_surface_host_stop", "libraries": deps, "personalities": personalities,
        "vtable": overrides}))
    return spec


def link(tmp, target, port, build=False, aes_probe=False, apfs=False, aes_compat=False):
    if (apfs or aes_probe or aes_compat) and port != 2:
        raise ValueError("APFS providers require the QEMU controller")
    sources = inputs(port, aes_probe, aes_compat, display=apfs)
    roots = ROOTS + VM_SERVICES if apfs or aes_probe or aes_compat else ROOTS
    kc.verify(m4=True)
    if kc.digest(SOURCE) != kc.PIN:
        raise ValueError("unknown 26B123 vma2")
    kc.pinned(tmp, "k27/kc27-layout.py", "scripts/fileset_kc.py", "scripts/kc-build.py",
              "scripts/kc_native.py", "scripts/kc_reloc.py")
    (tmp / "configs").mkdir()
    (tmp / "configs/kc-keep.txt").write_text("\n".join(roots) + "\n")
    def layout(kernel):
        sp.run([sys.executable, "-I", tmp / "k27/kc27-layout.py", SOURCE, kernel,
                "--write", tmp / "seg.sh"], check=True)
    if build:
        import os
        layout(kc.M4_KERNEL)
        for _ in range(2):
            sp.run(["bash", "kernel/build-xnu-x1e.sh", "--surface-m5"], cwd=ROOT,
                   env=dict(os.environ, XNU_KC_SEGADDRS=kc.linker_args(tmp)), check=True)
            layout(KERNEL)
            if kc.matches(kc.addresses(KERNEL), kc.linker_args(tmp)):
                break
    else:
        layout(KERNEL)
    if not kc.matches(kc.addresses(KERNEL), kc.linker_args(tmp)):
        raise ValueError("M5 kernel layout mismatch")
    specs = [compile_bridge(tmp, port)]
    native = {BUNDLE}
    if apfs:
        specs.append(compile_display(tmp / "display"))
        native.add(DISPLAY)
    if aes_probe:
        specs.append(compile_aes(tmp / "aes"))
        native.add(AES)
    elif aes_compat:
        specs.append(compile_aes(tmp / "aes", compat=True))
        native.add(AES_COMPAT)
    builder = tmp / "scripts/kc-build.py"
    mod = {"__name__": "surface_link", "__file__": str(builder)}
    exec(compile(builder.read_text().rsplit("\nmain()", 1)[0], builder, "exec"), mod)
    mod.update(json.loads((tmp / "seg.json").read_text()))
    mod["kc_reloc"].patch_stack_checks = lambda words: {}
    if mod["KEPT_POINTER_REBINDS"]:
        raise ValueError("unexpected pointer changes")
    parse = mod["fileset_kc"].Kernelcache
    original = parse(SOURCE.read_bytes())
    info = next(s for s in original.segments if s["name"] == "__PRELINK_INFO")["sections"][0]
    at = info["fileoff"]
    payload = original.data[at:at + info["size"]].split(b"\0")[0]
    entries = plistlib.loads(payload)["_PrelinkInfoDictionary"]
    required = mod["dependency_closure"](entries, roots) & set(original.entries)
    if set(roots) - required:
        raise ValueError("missing providers: " + repr(set(roots) - required))
    out = tmp / "m5.kc"
    mod["build"](SimpleNamespace(kc=SOURCE, kernel=KERNEL, output=out, keep=roots, native=specs))
    sp.run([sys.executable, HERE / "kc_fix_subtype.py", out], check=True)
    new = parse(out.read_bytes())
    if set(new.entries) != required | {"com.apple.kernel"} | native:
        raise ValueError("wrong member set")
    for name in required:
        kc.check_code(kc.code(original, name), kc.code(new, name))
    record = dict(kernel=kc.digest(KERNEL), source=kc.PIN, fileset=kc.digest(out),
                  port=port, members=sorted(new.entries), inputs=sources)
    out.replace(target / "m5.kc")
    (target / "record.json").write_text(json.dumps(record, sort_keys=True, indent=2) + "\n")
    print("Verified", len(new.entries), "members for", target.name)


def compile_desktop_driver(path, unit, port, *, sam=False):
    path.mkdir()
    compile_object(path, port, unit, DESKTOP_DRIVERS[unit], desktop=True,
                   tablet=sam and unit in ("X1EEthernet", "X1ECpuMetal"))
    original = json.loads((HERE / "desktop-drivers.json").read_text())[unit]
    spec = path / (unit + ".json")
    spec.write_text(json.dumps(dict(original, objects=str(path / "objects.json")), indent=2) + "\n")
    return spec


def compile_wifi(path):
    """Keep the independently built Ath12kWifi component out of the tablet's own drivers."""
    path.mkdir()
    base = ROOT / "build/ath12k"
    if (base / "src/.ref-revision").read_text().strip() != ATH_PIN:
        raise ValueError("unexpected Ath12kWifi revision")
    ath = json.loads((base / "obj/objects.json").read_text())
    if len(ath) != 128 or len(set(ath)) != len(ath) or any(
            (base / "obj") not in Path(x).resolve().parents or not Path(x).is_file() for x in ath):
        raise ValueError("build the pinned Ath12kWifi objects before the radio profile")
    mhi = runpy.run_path(str(ROOT / "drivers/wifi/surface_mhi.py"))
    ath = mhi["build"](path, ath)
    recipe = DESKTOP_KERNEL.parent / "kernel-el2/obj/DEVELOPMENT_ARM64_BCM2837/iokit/DEVELOPMENT/IOPlatformExpert.cpo.json"
    objects = []
    for unit in ("X1EWifi", "X1EApple80211", "X1EWifiAwdl"):
        src = ROOT / "drivers/wifi" / (unit + ".cpp")
        rec, args = object_recipe(recipe, src)
        obj = str(path / (unit + ".o"))
        sp.run(args + ["-DSURFACE_2076=1", "-I", str(base / "src/include"),
                       "-isystem", str(WORK / "headers"), "-o", obj], cwd=rec["directory"], check=True)
        objects.append(obj)
    (path / "objects.json").write_text(json.dumps(objects + ath))
    deps = {"com.apple.kpi." + name: "18.0.0" for name in
            ("bsd", "iokit", "libkern", "mach", "private", "unsupported")}
    spec = path / "wifi.json"
    spec.write_text(json.dumps({
        "name": "X1EWifi", "bundle": WIFI, "version": "1.0.0",
        "objects": str(path / "objects.json"), "libraries": deps,
        "start": "_x1e_wifi_start", "stop": "_x1e_wifi_stop",
        "personalities": {"X1EWifi": {"CFBundleIdentifier": WIFI, "IOClass": "X1EWifi",
            "IOProviderClass": "IOResources", "IOResourceMatch": "SurfaceWifiReady",
            "IOMatchCategory": "X1EWifi"}}}))
    return spec


def compile_tablet(path, unit, port=3):
    """One driver of the tablet. The platform's starts with IOKit itself, the others with the boot disk's controller."""
    path.mkdir()
    compile_object(path, port, unit, desktop=True)
    bundle, name = "org.surfacedarwin.driver." + unit, unit.removeprefix("Surface").lower()
    deps = {"com.apple.kpi." + kpi: "18.0.0" for kpi in
            ("bsd", "iokit", "libkern", "mach", "private", "unsupported")}
    # 27.3-0.1.6: the internal disk's driver does not wait for the external one's controller, for the system may start from it.
    match = {"SurfacePlatform": "IOKit", "SurfaceOff": "IOKit", "SurfaceNVMe": "IOBSD", "SurfaceAudio": "IOBSD", "SurfaceCamera": "IOBSD", "SurfaceVideo": "IOBSD", "SurfaceNpu": "IOBSD"}.get(unit, "SurfaceM5URS0")
    personalities = {unit: {"CFBundleIdentifier": bundle, "IOClass": unit, "IOProviderClass": "IOResources",
                            "IOResourceMatch": match, "IOMatchCategory": unit}}
    if unit == "SurfaceTouch":
        deps["com.apple.iokit.IOHIDFamily"] = "2.0.0"
        personalities["SurfaceTouchEvent"] = {
            "IOClass": "IOHIDEventDriver", "IOProviderClass": "IOHIDInterface",
            "CFBundleIdentifier": "com.apple.iokit.IOHIDFamily",
            "IOParentMatch": {"IOProviderClass": "SurfaceTouchScreen"},
            "DeviceUsagePairs": [{"DeviceUsagePage": 13, "DeviceUsage": 4}],
            "DigitizerCollectionDispatch": True, "DisplayIntegrated": True, "HIDDefaultBehavior": "", "IOProbeScore": 3000}
    if unit == "SurfaceButtons":
        deps["com.apple.iokit.IOHIDFamily"] = "2.0.0"
        personalities["SurfaceButtonsEvent"] = {
            "IOClass": "IOHIDEventDriver", "IOProviderClass": "IOHIDInterface",
            "CFBundleIdentifier": "com.apple.iokit.IOHIDFamily",
            "IOParentMatch": {"IOProviderClass": "SurfaceButtonsDevice"},
            "DeviceUsagePairs": [{"DeviceUsagePage": 12, "DeviceUsage": 1}],
            "HIDDefaultBehavior": "", "IOProbeScore": 3000}
    if unit in ("SurfaceNVMe", "SurfaceUSB4"):
        deps["com.apple.iokit.IOStorageFamily"] = "2.1"
    if unit in ("SurfaceVideo", "SurfaceNpu"):
        deps["com.apple.iokit.IOSurface"] = "1.0"
    if unit == "SurfaceAudio":
        # The light sensor is a HID device; what stands on it lets the system's own part for such sensors find it (X1EAmbientLight.h).
        deps["com.apple.iokit.IOHIDFamily"] = "2.0.0"
        personalities["SurfaceLight"] = {"CFBundleIdentifier": bundle, "IOClass": "X1EAmbientLightService", "IOProviderClass": "IOHIDInterface",
            "VendorID": 0x05AC, "PrimaryUsagePage": 0x20, "PrimaryUsage": 0x41, "HIDServiceSupport": True,
            "IOCFPlugInTypes": {"0516B563-B15B-11DA-96EB-0014519758EF": "AppleHIDALSService.kext/Contents/PlugIns/AppleHIDALS.plugin"}}
    table = {}
    if unit == "SurfaceSAM":
        # The charge limit: powerd looks for an AppleSMC, and ours is one (drivers/battery/SurfaceSMC.h).
        deps["com.apple.driver.AppleSMC"] = "1.0.0"
        table = {"vtable": {"class": "SurfaceSMC", "base": "AppleSMC", "base_kext": "com.apple.driver.AppleSMC", "slots": 311, "ignore_slots": [16]}}
    spec = path / (name + ".json")
    spec.write_text(json.dumps({
        "name": unit, "bundle": bundle, "version": "1.0.0", "objects": str(path / "objects.json"),
        "libraries": deps, "start": f"_surface_{name}_start", "stop": f"_surface_{name}_stop",
        "personalities": personalities, **table}))
    return spec


def check_series(stage):
    """The tree that is built has exactly the patches that are here. In 27.3-0.10.29 one was written, entered and described, and never built."""
    now = "".join(f"{sha256(p.read_bytes()).hexdigest()}  {p.relative_to(ROOT)}\n" for p in sorted((ROOT / "kernel/patches").rglob("*.patch"), key=str))
    known = stage / "patches.sum"
    if not known.exists() or known.read_text() != now:
        raise ValueError(f"{stage} was laid out with other patches: move it away and run kernel/prepare-kernel.sh again")


def link_desktop(tmp, target, port, build=False, *, urs1=False, sam=False):
    """Use the original 26C60 collection with the Surface storage and GOP drivers."""
    if sam and not urs1:
        raise ValueError("SAM requires the dual-port desktop")
    if urs1 and port != 3:
        raise ValueError("URS1 requires Surface boot storage")
    if port not in (2, 3) or kc.digest(DESKTOP_SOURCE) != DESKTOP_PIN:
        raise ValueError("Desktop requires the original 26C60 vma2 KC and boot storage controller")
    kc.pinned(tmp, "configs/kc-keep.txt", "k27/kc27-layout.py", "scripts/fileset_kc.py",
              "scripts/kc-build.py", "scripts/kc_native.py", "scripts/kc_reloc.py")

    def layout(kernel):
        sp.run([sys.executable, HERE / "kc_layout_x1e.py", tmp, DESKTOP_SOURCE,
                kernel, "--write", tmp / "seg.sh"], check=True)

    if build:
        initial = DESKTOP_KERNEL if DESKTOP_KERNEL.is_file() else kc.M4_KERNEL
        layout(initial)
        for attempt in range(3):
            before = time.time()
            built = sp.run(["bash", "kernel/build-xnu-x1e.sh", "--surface-m5"], cwd=ROOT,
                           env=dict(os.environ, X1E_KC_PROFILE="26C60",
                                    XNU_KC_SEGADDRS=kc.linker_args(tmp)))
            if built.returncode:
                # A kernel that grew much overlaps in the places counted for the old one. It is linked all the same: count again with it, once.
                linked = max((DESKTOP_KERNEL.parent / "kernel-el2").glob("obj*/*/mach.*.unstripped.noctf*"),
                             key=lambda p: p.stat().st_mtime, default=None)
                if attempt or not linked or linked.stat().st_mtime < before:
                    raise ValueError("the kernel did not build")
                layout(linked)
                continue
            layout(DESKTOP_KERNEL)
            if kc.matches(kc.addresses(DESKTOP_KERNEL), kc.linker_args(tmp)):
                break
    else:
        layout(DESKTOP_KERNEL)
    if not kc.matches(kc.addresses(DESKTOP_KERNEL), kc.linker_args(tmp)):
        raise ValueError("Rebuild the 26C60 Surface kernel with its computed segment layout")
    kc.check_surface_kernel(DESKTOP_KERNEL)

    specs = [compile_bridge(tmp, port, desktop=True, desktop_input=urs1),
             compile_display(tmp / "display", port, desktop=True, tablet=sam)]
    specs.extend(compile_desktop_driver(tmp / unit, unit, port, sam=sam) for unit in DESKTOP_DRIVERS)
    if port == 2:
        specs.extend(compile_tablet(tmp / unit, unit, port) for unit in VIRT)
    if sam:
        specs.extend(compile_tablet(tmp / unit, unit) for unit in TABLET)
        specs.append(compile_wifi(tmp / "wifi"))
    roots = [line for line in (HERE / "kc-keep-x1e.txt").read_text().splitlines()
             if line and not line.startswith("#")]
    roots += ["com.apple.driver.DiskImages" + suffix for suffix in
              ("", ".FileBackingStore", ".KernelBacked", ".RAMBackingStore",
               ".ReadWriteDiskImage", ".UDIFDiskImage")]
    out = tmp / "m5.kc"
    with (target / "kc-build.log").open("wb") as log:
        sp.run([sys.executable, HERE / "kc_build_x1e.py", DESKTOP_SOURCE, DESKTOP_KERNEL, out,
                "--keep", *roots, "--native", *specs],
               env=dict(os.environ, X1E_KC_PROFILE="26C60", DVM_DIR=str(tmp),
                        SEGADDRS_JSON=str(tmp / "seg.json")), stdout=log, stderr=sp.STDOUT, check=True)
    if re.search(rb": [1-9][0-9]* problem slots", (target / "kc-build.log").read_bytes()):
        raise ValueError("Incompatible 26C60 kext vtable")
    sp.run([sys.executable, HERE / "kc_fix_subtype.py", out], check=True)

    builder = tmp / "scripts/kc-build.py"
    mod = {"__name__": "surface_desktop_link", "__file__": str(builder)}
    sys.path.insert(0, str(builder.parent))
    try:
        exec(compile(builder.read_text().rsplit("\nmain()", 1)[0], builder, "exec"), mod)
    finally:
        sys.path.pop(0)
    parse = mod["fileset_kc"].Kernelcache
    original = parse(DESKTOP_SOURCE.read_bytes())
    info = next(s for s in original.segments if s["name"] == "__PRELINK_INFO")["sections"][0]
    at = info["fileoff"]
    entries = plistlib.loads(original.data[at:at + info["size"]].split(b"\0")[0])["_PrelinkInfoDictionary"]
    roots += [lib for spec in specs for lib in json.loads(spec.read_text())["libraries"]]
    required = mod["dependency_closure"](entries, roots) & set(original.entries)
    native = {BUNDLE, DISPLAY, AES_COMPAT, AES_EAN, CPU_METAL, ETHERNET}
    if port == 2:
        native.update("org.surfacedarwin.driver." + unit for unit in VIRT)
    if sam:
        native.update((*TABLET_BUNDLES, WIFI))
    new = parse(out.read_bytes())
    if set(new.entries) != required | native | {"com.apple.kernel"}:
        raise ValueError("Wrong 26C60 desktop member set")
    info = next(s for s in new.segments if s["name"] == "__PRELINK_INFO")["sections"][0]
    at = info["fileoff"]
    linked = plistlib.loads(new.data[at:at + info["size"]].split(b"\0")[0])["_PrelinkInfoDictionary"]
    host, = (entry for entry in linked if entry.get("CFBundleIdentifier") == BUNDLE)
    personalities = host["IOKitPersonalities"]
    if sam:
        for bundle, spec in zip((*TABLET_BUNDLES, WIFI), specs[-1-len(TABLET):]):
            driver, = (entry for entry in linked if entry.get("CFBundleIdentifier") == bundle)
            if driver["IOKitPersonalities"] != json.loads(spec.read_text())["personalities"]:
                raise ValueError("wrong Surface radio or SAM binding")
    if (("SurfaceInputHost" in personalities) != urs1 or
            personalities != json.loads(specs[0].read_text())["personalities"]):
        raise ValueError("26C60 USB personalities differ from the selected Surface profile")
    # Our kernel is larger than Apple's and lies over the last extensions of the collection: these cannot be kept (com.apple.filesystems.udf and webdav).
    if lost := [name for name in sorted(required) if kc.code(original, name) != kc.code(new, name)]:
        raise ValueError(f"our kernel has taken the place of {lost}")
    for name in required:
        kc.check_code(kc.code(original, name), kc.code(new, name))
    record = dict(kernel=kc.digest(DESKTOP_KERNEL), source=DESKTOP_PIN, fileset=kc.digest(out),
                  port=port, urs1=urs1, members=sorted(new.entries),
                  inputs=inputs(port, display=True, desktop=True, sam=sam))
    if sam:
        record["sam"] = True
    out.replace(target / "m5.kc")
    (target / "record.json").write_text(json.dumps(record, sort_keys=True, indent=2) + "\n")
    print("Verified", len(new.entries), "26C60 desktop members for", target.name)


if __name__ == "__main__":
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--build-kernel", action="store_true")
    ap.add_argument("--urs1", action="store_true", help="add the measured URS1 input host alongside URS0")
    ap.add_argument("--sam", action="store_true", help="M6 tablet support on the dual-port 26C60 desktop")
    group = ap.add_mutually_exclusive_group(required=True)
    group.add_argument("--usb", type=Path)
    group.add_argument("--storage", type=Path, help="opt in to active URS0 with measured IORT aperture")
    group.add_argument("--virt", action="store_true")
    group.add_argument("--virt-apfs", action="store_true", help="QEMU macOS guest with Apple VM services")
    group.add_argument("--virt-aes-probe", action="store_true", help="QEMU only, test software AES. Current guests panic on hardware key requests")
    group.add_argument("--virt-aes-compat", action="store_true", help="QEMU only, upstream software AES with synthetic keys")
    args = ap.parse_args()
    desktop = os.environ.get("X1E_KC_PROFILE") == "26C60"
    if args.sam and not (args.storage and args.urs1 and desktop):
        ap.error("--sam requires 26C60 --storage and --urs1")
    if args.urs1 and not args.storage:
        ap.error("--urs1 requires --storage")
    if args.virt_apfs or args.virt_aes_probe or args.virt_aes_compat:
        port, dest = 2, WORK / ("virt-aes-compat" if args.virt_aes_compat else
                                "virt-aes-probe" if args.virt_aes_probe else "virt-apfs")
    else:
        port, dest = profile(args)
    if desktop:
        if not (args.virt_apfs or args.storage):
            ap.error("26C60 is the desktop boot for --virt-apfs or --storage")
        dest = DESKTOP / dest.name
    dest.mkdir(parents=True, exist_ok=True, mode=0o700)
    with tempfile.TemporaryDirectory(dir=dest) as tmp:
        if desktop:
            if args.build_kernel:
                check_series(DESKTOP / "kernel-el2")
            link_desktop(Path(tmp), dest, port, args.build_kernel, urs1=args.urs1, sam=args.sam)
        else:
            link(Path(tmp), dest, port, args.build_kernel, aes_probe=args.virt_aes_probe,
                 apfs=args.virt_apfs, aes_compat=args.virt_aes_compat)

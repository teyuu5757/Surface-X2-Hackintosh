// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// Create a new, local sparse Mac VM disk using Apple's installer. Never attach
// a block device or replace an existing directory. Run on Apple silicon.
import Foundation
import Virtualization

func fail(_ msg: String) -> Never {
    FileHandle.standardError.write(Data((msg + "\n").utf8))
    exit(1)
}

func install(_ image: VZMacOSRestoreImage, _ dir: URL) throws {
    guard let req = image.mostFeaturefulSupportedConfiguration,
          req.hardwareModel.isSupported else { fail("Host does not support this restore image") }
    guard ["26C60", "26C62"].contains(image.buildVersion) else { fail("Expected macOS 27.3 (26C60 or 26C62)") }
    if mkdir(dir.path, 0o700) != 0 { fail("Destination must be a new directory") }
    let disk = dir.appendingPathComponent("disk.img")
    let fd = open(disk.path, O_RDWR | O_CREAT | O_EXCL | O_NOFOLLOW, 0o600)
    guard fd >= 0, ftruncate(fd, 96 << 30) == 0, close(fd) == 0 else { fail("Sparse disk creation failed") }
    let platform = VZMacPlatformConfiguration()
    platform.hardwareModel = req.hardwareModel
    platform.machineIdentifier = VZMacMachineIdentifier()
    try platform.hardwareModel.dataRepresentation.write(to: dir.appendingPathComponent("model"))
    try platform.machineIdentifier.dataRepresentation.write(to: dir.appendingPathComponent("id"))
    platform.auxiliaryStorage = try VZMacAuxiliaryStorage(
        creatingStorageAt: dir.appendingPathComponent("aux"), hardwareModel: req.hardwareModel, options: [])
    let config = VZVirtualMachineConfiguration()
    config.platform = platform
    config.bootLoader = VZMacOSBootLoader()
    config.cpuCount = max(4, req.minimumSupportedCPUCount)
    config.memorySize = max(6 << 30, req.minimumSupportedMemorySize)
    config.storageDevices = [VZVirtioBlockDeviceConfiguration(attachment:
        try VZDiskImageStorageDeviceAttachment(url: disk, readOnly: false))]
    let gpu = VZMacGraphicsDeviceConfiguration()
    gpu.displays = [VZMacGraphicsDisplayConfiguration(widthInPixels: 1440, heightInPixels: 960, pixelsPerInch: 110)]
    config.graphicsDevices = [gpu]
    config.keyboards = [VZUSBKeyboardConfiguration()]
    config.pointingDevices = [VZUSBScreenCoordinatePointingDeviceConfiguration()]
    config.entropyDevices = [VZVirtioEntropyDeviceConfiguration()]
    try config.validate()
    let vm = VZVirtualMachine(configuration: config)
    let installer = VZMacOSInstaller(virtualMachine: vm, restoringFromImageAt: image.url)
    let timer = DispatchSource.makeTimerSource(queue: .main)
    timer.schedule(deadline: .now(), repeating: .seconds(30))
    timer.setEventHandler { print("Installing \(image.buildVersion) \(Int(installer.progress.fractionCompleted * 100))%"); fflush(stdout) }
    timer.resume()
    installer.install { outcome in
        timer.cancel()
        withExtendedLifetime((installer,vm)) {
            switch outcome {
            case .success: print("VM installation finished"); exit(0)
            case .failure(let error): fail("Installer error: \(error)")
            }
        }
    }
}

guard CommandLine.arguments.count == 3, VZVirtualMachine.isSupported else {
    fail("Usage on Apple silicon: install mac.ipsw NEW_DIRECTORY")
}
let dir = URL(fileURLWithPath: CommandLine.arguments[2], isDirectory: true)
VZMacOSRestoreImage.load(from: URL(fileURLWithPath: CommandLine.arguments[1])) { result in
    DispatchQueue.main.async {
        do { try install(result.get(), dir) }
        catch { fail("Restore image error: \(error)") }
    }
}
RunLoop.main.run()

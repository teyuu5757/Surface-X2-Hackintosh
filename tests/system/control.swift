// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// Control boot with Apple's VM firmware, kernel and device model. Never open
// the installer output for writing or connect the guest to the network.
import AppKit
import ScreenCaptureKit
import Virtualization

func fail(_ reason: String) -> Never {
    FileHandle.standardError.write(Data((reason + "\n").utf8))
    exit(1)
}

@MainActor
func boot(_ dir: URL, _ out: URL) async throws {
    let temp = out.appendingPathComponent("work", isDirectory: true)
    guard mkdir(temp.path, 0o700) == 0 else { fail("Could not create private directory") }
    defer { try? FileManager.default.removeItem(at: temp) }
    for name in ["model", "id", "aux", "disk.img"] {
        let src = dir.appendingPathComponent(name)
        let dst = temp.appendingPathComponent(name)
        let info = try src.resourceValues(forKeys: [.isRegularFileKey, .isSymbolicLinkKey])
        guard info.isRegularFile == true, info.isSymbolicLink == false,
              clonefile(src.path, dst.path, UInt32(CLONE_NOFOLLOW)) == 0 else {
            throw CocoaError(.fileReadUnsupportedScheme)
        }
    }
    func data(_ name: String) throws -> Data { try Data(contentsOf: temp.appendingPathComponent(name)) }
    guard let model = VZMacHardwareModel(dataRepresentation: try data("model")),
          model.isSupported, let id = VZMacMachineIdentifier(dataRepresentation: try data("id")) else {
        throw CocoaError(.fileReadCorruptFile)
    }
    let platform = VZMacPlatformConfiguration()
    platform.hardwareModel = model
    platform.machineIdentifier = id
    platform.auxiliaryStorage = VZMacAuxiliaryStorage(url: temp.appendingPathComponent("aux"))
    let config = VZVirtualMachineConfiguration()
    config.platform = platform
    config.bootLoader = VZMacOSBootLoader()
    config.cpuCount = 4
    config.memorySize = 6 << 30
    config.storageDevices = [VZVirtioBlockDeviceConfiguration(attachment:
        try VZDiskImageStorageDeviceAttachment(url: temp.appendingPathComponent("disk.img"), readOnly: false))]
    let gpu = VZMacGraphicsDeviceConfiguration()
    gpu.displays = [VZMacGraphicsDisplayConfiguration(widthInPixels: 1440, heightInPixels: 960, pixelsPerInch: 110)]
    config.graphicsDevices = [gpu]
    config.keyboards = [VZUSBKeyboardConfiguration()]
    config.pointingDevices = [VZUSBScreenCoordinatePointingDeviceConfiguration()]
    config.entropyDevices = [VZVirtioEntropyDeviceConfiguration()]
    try config.validate()
    let vm = VZVirtualMachine(configuration: config)
    let rect = NSRect(x: 0, y: 0, width: 720, height: 480)
    let panel = NSPanel(contentRect: rect, styleMask: [.borderless, .nonactivatingPanel], backing: .buffered, defer: false)
    panel.isReleasedWhenClosed = false
    panel.hidesOnDeactivate = false
    panel.ignoresMouseEvents = true
    let view = VZVirtualMachineView(frame: rect)
    view.virtualMachine = vm
    panel.contentView = view
    panel.orderBack(nil)
    defer { panel.close() }
    try await vm.start()
    do {
        for i in 1...6 {
            try await Task.sleep(nanoseconds: 15_000_000_000)
            guard vm.state == .running else { throw CocoaError(.executableRuntimeMismatch) }
            let own = try await SCShareableContent.currentProcess
            guard let w = own.windows.first(where: { Int($0.windowID) == panel.windowNumber &&
                    $0.owningApplication?.processID == getpid() }) else { throw CocoaError(.fileNoSuchFile) }
            let settings = SCStreamConfiguration()
            settings.width = 720
            settings.height = 480
            settings.showsCursor = false
            let frame = try await SCScreenshotManager.captureImage(
                contentFilter: SCContentFilter(desktopIndependentWindow: w), configuration: settings)
            let bitmap = NSBitmapImageRep(cgImage: frame)
            guard let png = bitmap.representation(using: .png, properties: [:]) else {
                throw CocoaError(.fileWriteUnknown)
            }
            try png.write(to: out.appendingPathComponent("guest-\(i * 15).png"), options: .withoutOverwriting)
            print("Apple VM display captured at \(i * 15)s")
            fflush(stdout)
        }
    } catch {
        if vm.canStop { try? await vm.stop() }
        throw error
    }
    try await vm.stop()
}

guard CommandLine.arguments.count == 3, VZVirtualMachine.isSupported else {
    fail("Usage on Apple silicon: control INSTALLER_DIRECTORY NEW_RESULTS_DIRECTORY")
}
let root = URL(fileURLWithPath: CommandLine.arguments[1], isDirectory: true)
let out = URL(fileURLWithPath: CommandLine.arguments[2], isDirectory: true)
guard mkdir(out.path, 0o700) == 0 else { fail("Output directory must be new") }
let app = NSApplication.shared
app.setActivationPolicy(.accessory)
Task { @MainActor in
    do {
        try await boot(root, out)
        exit(0)
    } catch { fail("Control boot failed: \(error.localizedDescription)") }
}
app.run()

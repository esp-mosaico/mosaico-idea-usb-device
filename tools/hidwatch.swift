// INPUT idle check: counts the input reports PORT Input sends and the times it
// attaches or detaches. An idle board sends none. The device is opened without
// seizing it, so the Mac keeps using it as usual.
//   swiftc -O tools/hidwatch.swift -o /tmp/hidwatch && /tmp/hidwatch --seconds 1800 [--every 60]
import Foundation
import IOKit.hid

var seconds = 1800.0, every = 60.0
var args = CommandLine.arguments.dropFirst().makeIterator()
while let a = args.next() {
    if a == "--seconds", let v = args.next(), let d = Double(v) { seconds = d }
    if a == "--every", let v = args.next(), let d = Double(v) { every = d }
}

var reports = 0, attached = 0, detached = 0

let manager = IOHIDManagerCreate(kCFAllocatorDefault, IOOptionBits(kIOHIDOptionsTypeNone))
IOHIDManagerSetDeviceMatching(manager, [kIOHIDVendorIDKey: 0x303A, kIOHIDProductIDKey: 0x82A3] as CFDictionary)
IOHIDManagerRegisterDeviceMatchingCallback(manager, { _, _, _, _ in attached += 1 }, nil)
IOHIDManagerRegisterDeviceRemovalCallback(manager, { _, _, _, _ in detached += 1 }, nil)
IOHIDManagerRegisterInputReportCallback(manager, { _, _, _, _, _, _, _ in reports += 1 }, nil)
IOHIDManagerScheduleWithRunLoop(manager, CFRunLoopGetCurrent(), CFRunLoopMode.defaultMode.rawValue)
let rc = IOHIDManagerOpen(manager, IOOptionBits(kIOHIDOptionsTypeNone))
if rc != kIOReturnSuccess {
    print(String(format: "cannot open PORT Input (0x%08x); Input Monitoring permission for this terminal?", rc))
    exit(1)
}

let t0 = Date()
var total = 0
CFRunLoopRunInMode(.defaultMode, 1, false)
print("PORT Input attached \(attached) time(s) at start")
attached = 0
while Date().timeIntervalSince(t0) < seconds {
    CFRunLoopRunInMode(.defaultMode, min(every, seconds - Date().timeIntervalSince(t0)), false)
    total += reports
    print(String(format: "%6.0f s  reports %d  attached %d  detached %d", Date().timeIntervalSince(t0), reports, attached, detached))
    fflush(stdout)
    reports = 0
}
print("total reports \(total), attached \(attached), detached \(detached)")
exit(total == 0 && attached == 0 && detached == 0 ? 0 : 1)

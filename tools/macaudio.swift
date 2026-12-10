// CoreAudio play/record helper for tools/audio_loop.py. ffmpeg's avfoundation
// capture drops and stretches audio (a clean tone from the MacBook's own
// speaker records 0.4 % flat and smeared), so tests record through AudioQueue.
//   macaudio list
//   macaudio run --rec NAME --wav PATH --seconds S [--play NAME --freq HZ --amp A --lead S --warmup S]
// NAME matches a device name by substring. Playback starts --lead seconds into
// the recording and the tone --warmup seconds after that; both run at 48 kHz,
// 16-bit.
import AudioToolbox
import CoreAudio
import Foundation

struct Device {
    let id: AudioDeviceID
    let name: String
    let uid: String
    let inputs: Int
    let outputs: Int
    let rate: Double
}

func address(_ selector: AudioObjectPropertySelector, _ scope: AudioObjectPropertyScope = kAudioObjectPropertyScopeGlobal)
    -> AudioObjectPropertyAddress {
    AudioObjectPropertyAddress(mSelector: selector, mScope: scope, mElement: 0 /* main element */)
}

func string(_ id: AudioObjectID, _ selector: AudioObjectPropertySelector) -> String {
    var addr = address(selector)
    var value: Unmanaged<CFString>?
    var size = UInt32(MemoryLayout<Unmanaged<CFString>?>.size)
    guard AudioObjectGetPropertyData(id, &addr, 0, nil, &size, &value) == noErr, let v = value else { return "" }
    return v.takeRetainedValue() as String
}

func channels(_ id: AudioDeviceID, _ scope: AudioObjectPropertyScope) -> Int {
    var addr = address(kAudioDevicePropertyStreamConfiguration, scope)
    var size: UInt32 = 0
    guard AudioObjectGetPropertyDataSize(id, &addr, 0, nil, &size) == noErr, size > 0 else { return 0 }
    let raw = UnsafeMutableRawPointer.allocate(byteCount: Int(size), alignment: 16)
    defer { raw.deallocate() }
    guard AudioObjectGetPropertyData(id, &addr, 0, nil, &size, raw) == noErr else { return 0 }
    return UnsafeMutableAudioBufferListPointer(raw.assumingMemoryBound(to: AudioBufferList.self))
        .reduce(0) { $0 + Int($1.mNumberChannels) }
}

func devices() -> [Device] {
    var addr = address(kAudioHardwarePropertyDevices)
    let system = AudioObjectID(kAudioObjectSystemObject)
    var size: UInt32 = 0
    AudioObjectGetPropertyDataSize(system, &addr, 0, nil, &size)
    var ids = [AudioDeviceID](repeating: 0, count: Int(size) / MemoryLayout<AudioDeviceID>.size)
    AudioObjectGetPropertyData(system, &addr, 0, nil, &size, &ids)
    return ids.map { id in
        var rate: Float64 = 0
        var rateAddr = address(kAudioDevicePropertyNominalSampleRate)
        var rateSize = UInt32(MemoryLayout<Float64>.size)
        AudioObjectGetPropertyData(id, &rateAddr, 0, nil, &rateSize, &rate)
        return Device(id: id, name: string(id, kAudioObjectPropertyName), uid: string(id, kAudioDevicePropertyDeviceUID),
                      inputs: channels(id, kAudioObjectPropertyScopeInput),
                      outputs: channels(id, kAudioObjectPropertyScopeOutput), rate: rate)
    }
}

func fail(_ message: String) -> Never {
    FileHandle.standardError.write((message + "\n").data(using: .utf8)!)
    exit(2)
}

func check(_ status: OSStatus, _ what: String) {
    if status != noErr { fail("\(what) failed: \(status)") }
}

func find(_ name: String, input: Bool) -> Device {
    let matches = devices().filter { ($0.uid == name || $0.name.contains(name)) && (input ? $0.inputs : $0.outputs) > 0 }
    guard matches.count == 1 else { fail("expected exactly one \(input ? "input" : "output") device matching \"\(name)\"; found \(matches.count)") }
    return matches[0]
}

func setDevice(_ queue: AudioQueueRef, _ device: Device) {
    var uid: CFString = device.uid as CFString
    check(AudioQueueSetProperty(queue, kAudioQueueProperty_CurrentDevice, &uid, UInt32(MemoryLayout<CFString>.size)),
          "select \(device.name)")
}

func pcm16(_ channels: Int) -> AudioStreamBasicDescription {
    AudioStreamBasicDescription(mSampleRate: 48000, mFormatID: kAudioFormatLinearPCM,
                                mFormatFlags: kLinearPCMFormatFlagIsSignedInteger | kLinearPCMFormatFlagIsPacked,
                                mBytesPerPacket: UInt32(2 * channels), mFramesPerPacket: 1,
                                mBytesPerFrame: UInt32(2 * channels), mChannelsPerFrame: UInt32(channels),
                                mBitsPerChannel: 16, mReserved: 0)
}

func writeWav(_ path: String, _ samples: [Int16], channels: Int) {
    var d = Data()
    func put<T>(_ v: T) { withUnsafeBytes(of: v) { d.append(contentsOf: $0) } }
    let bytes = UInt32(samples.count * 2)
    d.append("RIFF".data(using: .ascii)!); put(UInt32(36) + bytes); d.append("WAVEfmt ".data(using: .ascii)!)
    put(UInt32(16)); put(UInt16(1)); put(UInt16(channels)); put(UInt32(48000)); put(UInt32(48000 * 2 * channels))
    put(UInt16(2 * channels)); put(UInt16(16)); d.append("data".data(using: .ascii)!); put(bytes)
    samples.withUnsafeBytes { d.append(contentsOf: $0) }
    FileManager.default.createFile(atPath: path, contents: d)
}

var args = Array(CommandLine.arguments.dropFirst())
guard let command = args.first else { fail("usage: macaudio list | run --rec NAME --wav PATH --seconds S [--play NAME]") }
func option(_ key: String) -> String? {
    guard let i = args.firstIndex(of: key), i + 1 < args.count else { return nil }
    return args[i + 1]
}

if command == "list" {
    for d in devices() {
        print("\(d.name)\tin=\(d.inputs)\tout=\(d.outputs)\trate=\(Int(d.rate))\tuid=\(d.uid)")
    }
    exit(0)
}
guard command == "run", let recName = option("--rec"), let wav = option("--wav") else { fail("run needs --rec and --wav") }
let seconds = Double(option("--seconds") ?? "6")!
let lead = Double(option("--lead") ?? "0.5")!
let freq = Double(option("--freq") ?? "1000")!
let amp = Double(option("--amp") ?? "0.0625")!
let warmup = Double(option("--warmup") ?? "0.5")!

let rec = find(recName, input: true)
let recChannels = min(rec.inputs, 2)
var recFormat = pcm16(recChannels)
var recorded = [Int16]()
recorded.reserveCapacity(Int((seconds + 1) * 48000) * recChannels)
let lock = NSLock()
var inQueue: AudioQueueRef?
check(AudioQueueNewInputWithDispatchQueue(&inQueue, &recFormat, 0, DispatchQueue(label: "rec")) { queue, buffer, _, _, _ in
    let n = Int(buffer.pointee.mAudioDataByteSize) / 2
    let p = buffer.pointee.mAudioData.assumingMemoryBound(to: Int16.self)
    lock.lock()
    recorded.append(contentsOf: UnsafeBufferPointer(start: p, count: n))
    lock.unlock()
    AudioQueueEnqueueBuffer(queue, buffer, 0, nil)
}, "record queue")
setDevice(inQueue!, rec)
for _ in 0..<8 {
    var b: AudioQueueBufferRef?
    check(AudioQueueAllocateBuffer(inQueue!, UInt32(480 * 2 * recChannels), &b), "record buffer")
    AudioQueueEnqueueBuffer(inQueue!, b!, 0, nil)
}

var outQueue: AudioQueueRef?
if let playName = option("--play") {
    let play = find(playName, input: false)
    var playFormat = pcm16(2)
    var phase = 0.0
    let step = 2 * Double.pi * freq / 48000
    // AudioQueue underruns for a few hundred ms after it starts, so the tone
    // waits behind silence.
    var quiet = Int(warmup * 48000)
    var left = Int((seconds - lead - warmup - 0.5) * 48000)
    let fill: (AudioQueueRef, AudioQueueBufferRef) -> Void = { queue, buffer in
        let frames = Int(buffer.pointee.mAudioDataBytesCapacity) / 4
        let p = buffer.pointee.mAudioData.assumingMemoryBound(to: Int16.self)
        for i in 0..<frames {
            var v: Int16 = 0
            if quiet > 0 {
                quiet -= 1
            } else if left > 0 {
                v = Int16(amp * 32767 * sin(phase))
                phase += step
                if phase > 2 * Double.pi { phase -= 2 * Double.pi }
                left -= 1
            }
            p[2 * i] = v
            p[2 * i + 1] = v
        }
        buffer.pointee.mAudioDataByteSize = UInt32(frames * 4)
        AudioQueueEnqueueBuffer(queue, buffer, 0, nil)
    }
    check(AudioQueueNewOutputWithDispatchQueue(&outQueue, &playFormat, 0, DispatchQueue(label: "play"), fill), "play queue")
    setDevice(outQueue!, play)
    for _ in 0..<4 {
        var b: AudioQueueBufferRef?
        check(AudioQueueAllocateBuffer(outQueue!, 480 * 4, &b), "play buffer")
        fill(outQueue!, b!)
    }
}

check(AudioQueueStart(inQueue!, nil), "start recording")
Thread.sleep(forTimeInterval: lead)
if let q = outQueue { check(AudioQueueStart(q, nil), "start playback") }
Thread.sleep(forTimeInterval: seconds - lead)
if let q = outQueue { AudioQueueStop(q, true) }
AudioQueueStop(inQueue!, true)
lock.lock()
writeWav(wav, recorded, channels: recChannels)
lock.unlock()
print("recorded \(recorded.count / recChannels) frames from \(rec.name) (\(recChannels) ch, device at \(Int(rec.rate)) Hz)")

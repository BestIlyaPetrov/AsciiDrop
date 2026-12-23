import Foundation

enum AsciiDropProtocol {
    static let service = "7b6f2d70-278a-4e37-90e0-ae1bc3649a02"
    static let control = "7b6f2d71-278a-4e37-90e0-ae1bc3649a02"
    static let text = "7b6f2d72-278a-4e37-90e0-ae1bc3649a02"
    static let status = "7b6f2d73-278a-4e37-90e0-ae1bc3649a02"

    static let claim: UInt8 = 0x01
    static let auth: UInt8 = 0x02
    static let begin: UInt8 = 0x03
    static let beginSecure: UInt8 = 0x08
    static let type: UInt8 = 0x04
    static let cancel: UInt8 = 0x05
    static let repeatLast: UInt8 = 0x06
    static let setPersistence: UInt8 = 0x07
    static let textChunk: UInt8 = 0x10

    static func ascii(_ string: String) throws -> Data {
        guard let data = string.data(using: .ascii) else {
            throw ClientError.message("AsciiDrop supports ASCII text only; remove emoji or accented characters.")
        }
        guard !data.isEmpty else { throw ClientError.message("Enter some text first.") }
        guard data.count <= 4096 else {
            throw ClientError.message("Text is too long (\(data.count) bytes; maximum is 4096).")
        }
        return data
    }

    static func checkLink(_ status: Data, claiming: Bool) throws {
        guard status == Data([1, 2, 0]) || status == Data([1, 2, 1]) else {
            throw ClientError.message("Update the stick firmware for LE Secure Connections.")
        }
        if claiming && status.last != 1 {
            throw ClientError.message("Forget AsciiDrop in macOS Bluetooth settings, hold BOOT and pair again.")
        }
    }

    static func claimFrame(token: Data) -> Data {
        Data([claim]) + token
    }

    static func beginFrame(_ text: Data, secure: Bool = false) -> Data {
        Data([secure ? beginSecure : begin] + littleEndian(UInt16(text.count)) + littleEndian(crc32(text)))
    }

    static func textFrames(_ text: Data) -> [Data] {
        stride(from: 0, to: text.count, by: 160).map { offset in
            Data([textChunk] + littleEndian(UInt16(offset)) + text[offset..<min(offset + 160, text.count)])
        }
    }

    static func statusMessage(_ data: Data) -> String {
        guard let code = data.first else { return "Empty device status" }
        let names: [UInt8: String] = [
            1: "Ready", 2: "Receiving text", 3: "Typing", 4: "Done",
            5: "Device error", 6: "Pairing is open", 7: "Paired"
        ]
        let name = names[code] ?? "Unknown device status (\(code))"
        guard data.count == 3 else { return name }
        let detail = Int(data[1]) | (Int(data[2]) << 8)
        if code == 5 {
            let errors = [1: "not paired", 2: "not authenticated", 3: "bad message",
                          4: "bad text", 5: "checksum mismatch", 6: "busy"]
            return "Device error: \(errors[detail] ?? String(detail))"
        }
        return "\(name): \(detail) characters"
    }

    private static func littleEndian<T: FixedWidthInteger>(_ value: T) -> [UInt8] {
        (0..<MemoryLayout<T>.size).map { UInt8(truncatingIfNeeded: value >> ($0 * 8)) }
    }

    private static func crc32(_ data: Data) -> UInt32 {
        var crc: UInt32 = 0xFFFFFFFF
        for byte in data {
            crc ^= UInt32(byte)
            for _ in 0..<8 {
                crc = (crc >> 1) ^ ((crc & 1 == 1) ? 0xEDB88320 : 0)
            }
        }
        return crc ^ 0xFFFFFFFF
    }
}

enum ClientError: LocalizedError {
    case message(String)

    var errorDescription: String? {
        if case let .message(message) = self { return message }
        return nil
    }
}

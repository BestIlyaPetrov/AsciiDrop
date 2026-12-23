import Foundation

@main
struct ProtocolCheck {
    static func main() throws {
        let text = try AsciiDropProtocol.ascii("123456789")
        precondition(Array(AsciiDropProtocol.beginFrame(text)) == [
            0x03, 0x09, 0x00, 0x26, 0x39, 0xF4, 0xCB
        ])
        precondition(Array(AsciiDropProtocol.beginFrame(text, secure: true)) == [
            0x08, 0x09, 0x00, 0x26, 0x39, 0xF4, 0xCB
        ])
        precondition(AsciiDropProtocol.textFrames(text).map(Array.init) == [[
            0x10, 0x00, 0x00, 0x31, 0x32, 0x33, 0x34, 0x35, 0x36, 0x37, 0x38, 0x39
        ]])
        let owner = Data(repeating: 0xab, count: 32)
        precondition(AsciiDropProtocol.claimFrame(token: owner) == Data([1]) + owner)
        try AsciiDropProtocol.checkLink(Data([1, 2, 1]), claiming: true)
        try AsciiDropProtocol.checkLink(Data([1, 2, 0]), claiming: false)
        precondition((try? AsciiDropProtocol.checkLink(Data([1, 0, 0]), claiming: false)) == nil)
        precondition((try? AsciiDropProtocol.checkLink(Data([1, 2, 0]), claiming: true)) == nil)
        precondition((try? AsciiDropProtocol.ascii("")) == nil)
        precondition((try? AsciiDropProtocol.ascii("é")) == nil)
        precondition((try? AsciiDropProtocol.ascii(String(repeating: "a", count: 4097))) == nil)
        let suite = "AsciiDropTests-\(UUID().uuidString)"
        let defaults = UserDefaults(suiteName: suite)!
        defer { defaults.removePersistentDomain(forName: suite) }
        let stick = Stick(id: UUID(), name: "Test stick")
        precondition(Stick.preferred(in: defaults) == nil)
        Stick.remember(stick, in: defaults)
        precondition(Stick.preferred(in: UserDefaults(suiteName: suite)!) == stick)
        Stick.remember(nil, in: defaults)
        precondition(Stick.preferred(in: defaults) == nil)
        defaults.set("invalid", forKey: "preferredSecureDeviceID")
        precondition(Stick.preferred(in: defaults) == nil)

        let hex = Data(String(repeating: "aB", count: 32).utf8)
        let token = try TokenStore.decode(hex)
        precondition(token == Data(repeating: 0xab, count: 32))
        precondition((try? TokenStore.decode(Data(hex.dropLast()))) == nil)
        precondition((try? TokenStore.decode(Data(repeating: 0x7a, count: 64))) == nil)
        print("Protocol, device preference and token decoding checks passed.")
    }
}

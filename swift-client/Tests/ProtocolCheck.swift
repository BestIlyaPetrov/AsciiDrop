import Foundation

@main
struct ProtocolCheck {
    static func main() throws {
        let text = try KeyRelayProtocol.ascii("123456789")
        precondition(Array(KeyRelayProtocol.beginFrame(text)) == [
            0x03, 0x09, 0x00, 0x26, 0x39, 0xF4, 0xCB
        ])
        precondition(KeyRelayProtocol.textFrames(text).map(Array.init) == [[
            0x10, 0x00, 0x00, 0x31, 0x32, 0x33, 0x34, 0x35, 0x36, 0x37, 0x38, 0x39
        ]])
        precondition(KeyRelayProtocol.claimFrame(code: 1234, token: Data(repeating: 0, count: 32)).prefix(5) ==
                     Data([0x01, 0xD2, 0x04, 0x00, 0x00]))
        precondition((try? KeyRelayProtocol.ascii("")) == nil)
        precondition((try? KeyRelayProtocol.ascii("é")) == nil)
        precondition((try? KeyRelayProtocol.ascii(String(repeating: "a", count: 4097))) == nil)
        let suite = "KeyRelayTests-\(UUID().uuidString)"
        let defaults = UserDefaults(suiteName: suite)!
        defer { defaults.removePersistentDomain(forName: suite) }
        let stick = Stick(id: UUID(), name: "Test stick")
        precondition(Stick.preferred(in: defaults) == nil)
        Stick.remember(stick, in: defaults)
        precondition(Stick.preferred(in: UserDefaults(suiteName: suite)!) == stick)
        Stick.remember(nil, in: defaults)
        precondition(Stick.preferred(in: defaults) == nil)
        defaults.set("invalid", forKey: "preferredDeviceID")
        precondition(Stick.preferred(in: defaults) == nil)

        let hex = Data(String(repeating: "aB", count: 32).utf8)
        let token = try TokenStore.decode(hex)
        precondition(token == Data(repeating: 0xab, count: 32))
        precondition((try? TokenStore.decode(Data(hex.dropLast()))) == nil)
        precondition((try? TokenStore.decode(Data(repeating: 0x7a, count: 64))) == nil)
        print("Protocol, device preference and token decoding checks passed.")
    }
}

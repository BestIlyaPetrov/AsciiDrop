import Foundation
import Security

enum TokenStore {
    // Matches the Python client's Keychain service and account format.
    private static let service = "KeyRelay owner token"

    static func load(for deviceID: UUID) -> Data? {
        let query: [String: Any] = [
            kSecClass as String: kSecClassGenericPassword,
            kSecAttrService as String: service,
            kSecAttrAccount as String: deviceID.uuidString,
            kSecReturnData as String: true,
            kSecMatchLimit as String: kSecMatchLimitOne
        ]
        var result: CFTypeRef?
        guard SecItemCopyMatching(query as CFDictionary, &result) == errSecSuccess,
              let stored = result as? Data,
              let hex = String(data: stored, encoding: .utf8),
              hex.count == 64 else { return nil }

        let bytes = stride(from: 0, to: hex.count, by: 2).compactMap { index -> UInt8? in
            let start = hex.index(hex.startIndex, offsetBy: index)
            let end = hex.index(start, offsetBy: 2)
            return UInt8(hex[start..<end], radix: 16)
        }
        return bytes.count == 32 ? Data(bytes) : nil
    }

    static func save(_ token: Data, for deviceID: UUID) throws {
        let hex = token.map { String(format: "%02x", $0) }.joined()
        let identity: [String: Any] = [
            kSecClass as String: kSecClassGenericPassword,
            kSecAttrService as String: service,
            kSecAttrAccount as String: deviceID.uuidString
        ]
        let update = SecItemUpdate(identity as CFDictionary,
                                   [kSecValueData as String: Data(hex.utf8)] as CFDictionary)
        if update == errSecSuccess { return }
        if update == errSecItemNotFound {
            var item = identity
            item[kSecValueData as String] = Data(hex.utf8)
            if SecItemAdd(item as CFDictionary, nil) == errSecSuccess { return }
        }
        throw ClientError.message("The stick was claimed, but its owner token could not be saved in Keychain. Pair it again before sending text.")
    }
}

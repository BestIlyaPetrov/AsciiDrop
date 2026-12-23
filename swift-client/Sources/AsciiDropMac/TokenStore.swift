import Foundation
import Security

enum TokenStore {
    // Keep the Python client's service, UUID account and hex encoding.
    private static func identity(_ id: UUID) -> [String: Any] {
        [kSecClass as String: kSecClassGenericPassword,
         kSecAttrService as String: "AsciiDrop owner token",
         kSecAttrAccount as String: id.uuidString]
    }

    private static func check(_ result: OSStatus) throws {
        guard result != errSecSuccess else { return }
        let reason = SecCopyErrorMessageString(result, nil) as String? ?? "Error \(result)"
        throw ClientError.message("Keychain: \(reason)")
    }

    static func load(for deviceID: UUID) throws -> Data {
        var query = identity(deviceID)
        query[kSecReturnData as String] = true
        query[kSecMatchLimit as String] = kSecMatchLimitOne
        var result: CFTypeRef?
        let status = SecItemCopyMatching(query as CFDictionary, &result)
        if status == errSecItemNotFound {
            throw ClientError.message("No saved key for this stick. Select it in pairing and enter its four-digit code.")
        }
        try check(status)
        guard let stored = result as? Data else { throw ClientError.message("Unreadable Keychain entry.") }
        return try decode(stored)
    }

    static func decode(_ stored: Data) throws -> Data {
        let invalid = ClientError.message("The saved AsciiDrop key is damaged. Pair this stick again.")
        guard stored.count == 64, let hex = String(data: stored, encoding: .ascii),
              hex.allSatisfy(\.isHexDigit) else { throw invalid }
        var bytes = Data()
        var remaining = hex[...]
        while !remaining.isEmpty {
            guard let byte = UInt8(remaining.prefix(2), radix: 16) else { throw invalid }
            bytes.append(byte)
            remaining = remaining.dropFirst(2)
        }
        return bytes
    }

    static func save(_ token: Data, for deviceID: UUID) throws {
        let hex = token.map { String(format: "%02x", $0) }.joined()
        let query = identity(deviceID)
        let value = [kSecValueData as String: Data(hex.utf8)]
        let status = SecItemUpdate(query as CFDictionary, value as CFDictionary)
        if status == errSecItemNotFound {
            var item = query
            item[kSecValueData as String] = Data(hex.utf8)
            try check(SecItemAdd(item as CFDictionary, nil))
        } else {
            try check(status)
        }
    }

    static func forget(_ id: UUID) throws {
        let status = SecItemDelete(identity(id) as CFDictionary)
        if status != errSecItemNotFound { try check(status) }
    }
}

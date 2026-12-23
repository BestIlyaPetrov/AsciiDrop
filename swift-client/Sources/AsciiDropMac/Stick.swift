import Foundation

struct Stick: Identifiable, Equatable {
    let id: UUID
    let name: String

    static func preferred(in defaults: UserDefaults = .standard) -> Stick? {
        guard let value = defaults.string(forKey: "preferredSecureDeviceID"),
              let id = UUID(uuidString: value) else { return nil }
        return Stick(id: id, name: defaults.string(forKey: "preferredDeviceName") ?? "AsciiDrop")
    }

    static func remember(_ stick: Stick?, in defaults: UserDefaults = .standard) {
        defaults.set(stick?.id.uuidString, forKey: "preferredSecureDeviceID")
        defaults.set(stick?.name, forKey: "preferredDeviceName")
    }
}

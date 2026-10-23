// swift-tools-version: 5.10
import PackageDescription

let package = Package(
    name: "KeyRelayMac",
    platforms: [.macOS(.v13)],
    products: [.executable(name: "KeyRelayMac", targets: ["KeyRelayMac"])],
    targets: [.executableTarget(name: "KeyRelayMac")]
)

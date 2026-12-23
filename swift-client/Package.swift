// swift-tools-version: 5.10
import PackageDescription

let package = Package(
    name: "AsciiDropMac",
    platforms: [.macOS(.v13)],
    products: [.executable(name: "AsciiDropMac", targets: ["AsciiDropMac"])],
    targets: [.executableTarget(name: "AsciiDropMac")]
)

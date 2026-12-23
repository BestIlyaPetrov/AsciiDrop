#!/bin/sh
set -eu

cd "$(dirname "$0")"
sdk=/Library/Developer/CommandLineTools/SDKs/MacOSX15.4.sdk
if [ -d "$sdk" ]; then
    swift build -c release --sdk "$sdk"
else
    sdk=$(xcrun --show-sdk-path)
    swift build -c release
fi
mkdir -p build
swiftc -sdk "$sdk" Sources/AsciiDropMac/Protocol.swift Sources/AsciiDropMac/Stick.swift \
    Sources/AsciiDropMac/TokenStore.swift Tests/ProtocolCheck.swift -o build/ProtocolCheck
build/ProtocolCheck
contents=build/AsciiDrop.app/Contents
mkdir -p "$contents/MacOS" "$contents/Resources"
cp .build/release/AsciiDropMac "$contents/MacOS/AsciiDropMac"
cp Info.plist "$contents/Info.plist"
cp Resources/AsciiDrop.icns "$contents/Resources/"
codesign --force --sign - --timestamp=none build/AsciiDrop.app
printf 'Built %s\n' "$(pwd)/build/AsciiDrop.app"

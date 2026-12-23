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
swiftc -sdk "$sdk" Sources/KeyRelayMac/Protocol.swift Sources/KeyRelayMac/Stick.swift \
    Sources/KeyRelayMac/TokenStore.swift Tests/ProtocolCheck.swift -o build/ProtocolCheck
build/ProtocolCheck
mkdir -p build/KeyRelay.app/Contents/MacOS
cp .build/release/KeyRelayMac build/KeyRelay.app/Contents/MacOS/KeyRelayMac
cp Info.plist build/KeyRelay.app/Contents/Info.plist
codesign --force --sign - --timestamp=none build/KeyRelay.app
printf 'Built %s\n' "$(pwd)/build/KeyRelay.app"

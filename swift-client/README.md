# Native macOS client

This is a separate SwiftUI client for the existing KeyRelay stick. It uses macOS CoreBluetooth and Keychain, and needs no third-party packages. The Python client remains in `sender/`.

## Build and run on this Mac

The Apple Command Line Tools already installed on this Mac are enough. In Terminal, from the repository root:

```sh
cd swift-client
sh build.sh
open build/KeyRelay.app
```

The built app is `swift-client/build/KeyRelay.app`. The build script uses the installed macOS 15.4 SDK on this Mac because its current default SDK and Swift compiler have a patch-version mismatch. On another Mac without that SDK, it uses the default SDK. To rebuild after a change, run `sh build.sh` again and reopen the app.

No Apple Developer account, App Store review, or notarization is needed to run this locally. The script applies an ad hoc local code signature. macOS will ask for Bluetooth access the first time the app scans.

## Use

Plug the KeyRelay stick into the target computer, launch this app on your Mac, and click **Scan**. Select the stick. If it has already been claimed by the Python client on this Mac, this app reads the same owner token from Keychain. Otherwise, hold the stick's BOOT button for three seconds, enter the displayed four-digit code, and click **Claim selected**.

**Type** sends the visible text box. **Paste** reads plain text from the clipboard at click time and sends it without showing it in the app. The stick types into the field focused on the target computer. **Repeat last** and **Stop** send the matching stick commands. The check box controls whether the stick keeps the last text after unplugging; the stick can still repeat the last text while it remains powered, even when the box is off.

The firmware currently supports ASCII text and a US keyboard layout, with a 4096-byte limit. The clipboard content remains in the Mac's clipboard until you clear or replace it. This app has not yet been tested with a physical stick; the build and protocol tests verify the local software only.

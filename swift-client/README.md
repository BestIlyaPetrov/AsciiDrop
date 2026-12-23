# Native macOS client

This is a separate SwiftUI client for the existing AsciiDrop stick. It uses macOS CoreBluetooth and Keychain, and needs no third-party packages. The Python client remains in `sender/`.

## Build and run on this Mac

With Apple Command Line Tools installed, run these commands in Terminal from the repository root.

```sh
cd swift-client
sh build.sh
open build/AsciiDrop.app
```

The built app is `swift-client/build/AsciiDrop.app`. The build script uses the installed macOS 15.4 SDK on this Mac because its current default SDK and Swift compiler have a patch-version mismatch. On another Mac without that SDK, it uses the default SDK. To rebuild after a change, run `sh build.sh` again and reopen the app.

No Apple Developer account, App Store review, or notarization is needed to run this locally. The script applies an ad hoc local code signature. macOS will ask for Bluetooth access the first time the app scans.

## Use

Plug the stick into the target computer and launch the app. It scans automatically.

- **Already paired with AsciiDrop on this Mac?** Select your stick and click **Use saved key** once. Both AsciiDrop senders share the same Keychain entry.
- **Upgrading from four-digit pairing?** Flash the new firmware and forget the old Bluetooth device in macOS System Settings. Pair again to create a new owner key.
- **New pairing?** Select the stick, hold BOOT for three seconds and click **Pair**. Enter the six digits shown on the stick in the macOS Bluetooth dialog. Finish within one minute. If the stick does not show a fresh passkey, cancel and check for an existing Bluetooth bond.

After authentication the app remembers the stick's Bluetooth identifier and name. It keeps the connection open between commands and reconnects on launch or when the stick returns. Wait for **Device Connected** before sending. If a transfer is interrupted, check the target before resending. AsciiDrop never resends automatically.

Use **Settings → Reconnect** to retry after a Keychain access problem. **Pair or switch stick** opens discovery. **Back** returns to your existing stick. **Forget stick** deletes the selected stick's shared Keychain entry after confirmation. Quit the native app before switching to the Python sender so the stick can advertise again.

**Secure Paste** types the clipboard once and bypasses Repeat and persistent storage. It leaves the previous ordinary Repeat entry and Mac clipboard unchanged. Update the firmware first.

**Type** sends the visible text box. **Paste** reads plain text from the clipboard at click time and sends it without showing it in the app. The stick types into the field focused on the target computer. **Repeat last** and **Stop** send the matching stick commands. The check box controls whether the stick keeps the last text after unplugging; the stick can still repeat the last text while it remains powered, even when the box is off.

The firmware currently supports ASCII text and a US keyboard layout, with a 4096-byte limit. The clipboard content remains in the Mac's clipboard until you clear or replace it. This app has not yet been tested with a physical stick; the build and protocol tests verify the local software only.

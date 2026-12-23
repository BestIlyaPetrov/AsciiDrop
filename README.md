# <img src="swift-client/Resources/AsciiDrop.png" width="48" alt=""> AsciiDrop

AsciiDrop lets your Mac send text to another computer through a small ESP32-S3 USB stick. The stick appears to the receiving computer as an ordinary USB keyboard, so nothing needs to be installed on that computer.

```text
Mac sender app  -- encrypted Bluetooth --  AsciiDrop stick  -- USB keyboard -- target computer
```

It is useful when setting up a new machine: copy a password from your password manager on the Mac, click **Secure Paste**, and AsciiDrop types it into the focused field on the new computer. It also works well for pasting commands from ChatGPT (or any other app) directly into a terminal on that computer.

> Treat the target computer's focused field as the destination. AsciiDrop types immediately; it does not know whether the cursor is in a password field, terminal, chat, or document.

## What it does

- Sends text from a Mac to a nearby AsciiDrop stick over Bluetooth Low Energy.
- Types that text as USB HID keyboard input on the computer the stick is plugged into.
- Works with computers that accept a standard USB keyboard; no target-side app, driver, account, or network connection is needed.
- Lets the stick repeat the last ordinary Paste or Type, and stop typing from either the Mac app or the stick's BOOT button.
- Keeps device ownership on the sending Mac. Pairing a new Mac requires a physical action on the stick plus its displayed code.

## Project layout

- `sender/` — Python/Tkinter sender for macOS.
- `swift-client/` — native SwiftUI macOS sender; see its [README](swift-client/README.md).
- `firmware/` — ESP-IDF firmware for the Waveshare ESP32-S3-GEEK stick.
- `tests/` — protocol tests shared by the sender and firmware.

## Everyday use

1. Plug the AsciiDrop stick into the computer you want to type on.
2. Open the native Mac app and wait for **Connected**. In the Python sender, click **Scan** and select the stick.
3. If the native app has no preferred stick yet, select your previously paired stick and click **Use saved key** once.
4. Put the cursor in the destination field or terminal on the target computer.
5. Choose one of these actions on the Mac:
   - **Secure Paste** reads the clipboard once and types it without adding it to Repeat or saving it to flash, even with Remember enabled. Use this for passwords. Update the stick firmware first. Older firmware rejects the request before clipboard text is sent.
   - **Paste** types the clipboard and makes it available for Repeat.
   - **Type** — sends the text in the app's editor. This is handy for commands or multi-line snippets copied from ChatGPT.
   - **Repeat last** — types the last ordinary Paste or Type again. Secure Paste leaves that entry intact.
   - **Stop** — stops typing in progress.

The target computer receives keypresses, not a clipboard update. If you are sending a command to a terminal, review it before sending—then press Enter yourself unless the text intentionally includes a newline.

### First-time pairing and upgrades

Upgrade the firmware and sender together. The new service uses a different UUID. If you used the older four-digit pairing flow, forget the stick in System Settings → Bluetooth before pairing again. The old owner key cannot authorize the new firmware.

1. Plug in the stick normally. Open just one sender and select the stick. In Python click **Scan** first.
2. Hold **BOOT** for three seconds to open the one-minute pairing window.
3. Click **Pair**. Enter the six digits displayed on the stick, including leading zeros, in the **macOS Bluetooth dialog**. Cancel if the stick does not show a fresh passkey.
4. After pairing, both senders share the new owner token in Mac Keychain. Use **Use saved key** in Swift if you first paired in Python.

If the system bond remains after the app key is forgotten, forget the device in macOS Bluetooth settings before repeating these steps. Test with harmless text after pairing and again after unplugging and reconnecting.

The BOOT button also provides simple local control:

- Short press while idle: repeat the last ordinary Paste or Type.
- Press while typing: stop immediately.
- Hold for three seconds: open the pairing window.
- Hold while plugging the stick into the development Mac: enter firmware download mode.

## Run the Python macOS sender

Requires Python 3 and macOS Bluetooth permission.

```bash
python3 -m venv .venv
source .venv/bin/activate
python -m pip install -r sender/requirements.txt
python sender/sender.py
```

The first scan prompts for Bluetooth access. On macOS, owner tokens are stored in Keychain. The app reads the clipboard only when you click **Paste** or **Secure Paste**.

## Run the native macOS sender

The native SwiftUI client needs no third-party packages:

```bash
cd swift-client
sh build.sh
open build/AsciiDrop.app
```

See [swift-client/README.md](swift-client/README.md) for details.

## Firmware

The firmware targets the Waveshare ESP32-S3-GEEK and uses ESP-IDF, TinyUSB, and NimBLE. To build it, activate your ESP-IDF environment and run:

```bash
cd firmware
idf.py set-target esp32s3
idf.py build
```

To flash or recover the stick:

1. Unplug it.
2. Hold **BOOT** while plugging it directly into the development Mac, then release it.
3. Find the serial port via `ls /dev/cu.usbmodem*`.
4. Flash it with ESP-IDF:

   ```bash
   cd firmware
   idf.py -p /dev/cu.usbmodemYOUR_PORT flash
   ```

5. Unplug and reconnect the stick normally.

The development build exposes both a keyboard and a TinyUSB CDC diagnostics serial port. A release build can omit the diagnostics interface to enumerate as keyboard-only.

## Security and limitations

AsciiDrop is designed to make a physical, local workflow more convenient—not to make typing magically risk-free.

- The stick requires authenticated LE Secure Connections with a 128-bit key. Typing also requires the owner token.
- Claiming or replacing an owner requires a fresh Bluetooth passkey exchange during the physical pairing window.
- The sender never displays clipboard text after either paste action, but the source app and macOS clipboard retain it under their normal behavior. Clear or replace the clipboard after handling a secret if needed.
- The current protocol is limited to **ASCII with a US keyboard layout**, up to 4,096 bytes. Emoji, accented characters, and other Unicode text are rejected before sending.
- The stick types into whichever application currently has keyboard focus. Check focus before sending secrets or commands.
- Secure Paste uses the same BLE encryption as Paste. The firmware clears its receive buffer after handing off the text and clears the typing buffer on completion, cancellation or typing error. It cannot clear the Mac clipboard or control what the receiving computer saves.
- **Remember last text after unplugging** is off by default. Leave it off for passwords and other secrets, since enabling it allows the stick to retain the last payload across unplugging.

## Development notes

The BLE protocol is intentionally small: after authentication, the sender transfers a bounded payload with a CRC32 and then asks the stick to type it. The matching definitions live in `sender/protocol.py` and `firmware/main/protocol.h`; keep them in sync when changing the protocol.

Run the protocol tests with:

```bash
python -m unittest discover -s tests
```


# AsciiDrop
# <img src="swift-client/Resources/AsciiDrop.png" width="200" alt=""> 

I got tired of manually typing long passwords every time I set up a new computer. All my passwords are stored in a password manager on my Mac, but there's no way to copy and paste them into a new PC during setup. I wanted something as simple as AirDrop for sending login credentials between the two devices. So I built AsciiDrop to send text over Bluetooth to a USB device plugged into the target computer.

## How it works

The stick is a Waveshare ESP32-S3-GEEK board running AsciiDrop firmware. That’s the small program on the board that turns text into keystrokes. Plug the stick into the PC and pair it with your Mac. The Mac app sends text to the stick over an encrypted Bluetooth connection. The stick types that text over USB, one character at a time.

To the PC, the stick looks like a regular USB keyboard. That’s why it can type on a setup screen without a PC app or an internet connection. You can use it for usernames and setup commands, too.

To send a password, click the password field on the PC and copy the password on your Mac. Then click **Secure Paste** in AsciiDrop. The stick types it once and skips saving it for later.

```text
Mac → encrypted BLE → AsciiDrop stick → USB keyboard input → focused field on the PC
```

**Before sending a password**, test with harmless text. The stick types wherever the cursor is. It supports **ASCII text on a US keyboard layout**, up to 4,096 bytes per send.

## What to buy

[**Buy the Waveshare ESP32-S3-GEEK on Amazon**](https://a.co/d/03oSZdIL) · [Check the board on Waveshare](https://docs.waveshare.com/ESP32-S3-GEEK)

Look for the model with a **USB-A plug, 1.14-inch LCD, and BOOT button**. The display shows the pairing code. If your Mac or PC only has USB-C, use a USB-C to USB-A adapter that supports data.

A new board needs AsciiDrop firmware. **Flash it once on your Mac**, then move it to the PC. If someone already flashed the current firmware for you, skip step 2.

## 1. Download the project

On GitHub, choose **Code → Download ZIP** and unzip it. Put the folder in a path without spaces for the firmware tools. Open Terminal, type `cd ` with a trailing space, drag the unzipped folder into Terminal, and press Return.

Every command below starts in that folder, the one containing `firmware`, `scripts`, `sender`, and `swift-client`. Repeat the drag-and-drop step whenever you open a new Terminal window.

Install Apple’s Command Line Tools if needed. Wait for the installer to finish before continuing.

```sh
xcode-select --install
```

| What you want to do | What you need |
| --- | --- |
| [Flash a new stick](#2-flash-the-stick-once) | ESP-IDF 6.1. Its installer manages its own Python environment. |
| [Use the native Mac app](#3a-install-the-native-mac-app-recommended) | macOS 13+, Swift 5.10+ and the macOS SDK. No Python environment for this app. |
| [Use the Python app](#3b-run-the-python-app) | Python 3.10+ with Tkinter. The installer creates one local `.venv` for Bleak. |

Choose **one** sender. Both work with the same firmware.

## 2. Flash the stick once

This replaces the board’s existing firmware. Leave the stick unplugged while you build.

### Install the firmware tools

Install [Homebrew](https://brew.sh/) if needed and follow its Terminal instructions to add `brew` to your PATH. Then install [Espressif’s macOS tools](https://docs.espressif.com/projects/esp-idf/en/v6.1/esp32/get-started/macos-setup.html). Skip installation if you already have ESP-IDF 6.1.

```sh
brew install libgcrypt glib pixman sdl2 libslirp dfu-util cmake python
brew tap espressif/eim
brew install eim
eim install -i v6.1
```

Run the **activation command printed by the installer** in this Terminal. With the default location it typically looks like the first line below. Use your actual path if different. Check that the version says 6.1.

```sh
source "$HOME/.espressif/tools/activate_idf_v6.1.sh"
idf.py --version
```

### Build and flash

```sh
idf.py -C firmware set-target esp32s3
idf.py -C firmware build
```

1. Hold **BOOT** while plugging the stick into the **Mac**, then release it.
2. Run `ls /dev/cu.usbmodem*`. If several ports appear, unplug the stick and compare the list, then repeat step 1. Choose the port that appears with the stick.
3. Replace `/dev/cu.usbmodem101` below with that port and run the command. Leave the stick connected until flashing finishes.

```sh
idf.py -C firmware -p /dev/cu.usbmodem101 flash
```

Unplug the stick and plug it into the **PC** with BOOT released. Open a **fresh Terminal window** on the Mac and return to the project folder. This keeps the firmware environment separate from the sender.

## 3A. Install the native Mac app (recommended)

Quit any running copy of AsciiDrop. Check that Swift is 5.10 or newer, then build and launch.

```sh
swift --version
sh scripts/install-swift.sh
open "$HOME/Applications/AsciiDrop.app"
```

The script runs the [Swift build](swift-client/README.md), checks the protocol, signs the app locally, and installs or updates it in your home folder’s Applications directory. No Apple Developer account is required. Next time, open **AsciiDrop** from Finder. To build without installing, run `sh swift-client/build.sh` and open `swift-client/build/AsciiDrop.app`.

Continue to [pairing](#4-pair-and-test).

## 3B. Run the Python app

Use this option if you prefer the Tkinter interface. If you already have Python 3.10+ with Tkinter, run these commands from the project folder.

```sh
sh scripts/install-python.sh
.venv/bin/python sender/sender.py
```

If Python or Tkinter is missing, install a matching pair with [Homebrew](https://brew.sh/) and choose that interpreter when creating the environment.

```sh
brew install python@3.13 python-tk@3.13
PYTHON=python3.13 sh scripts/install-python.sh
.venv/bin/python sender/sender.py
```

The script creates or reuses `.venv`, installs [Bleak and its dependencies](sender/requirements.txt), and runs the protocol tests. **No activation is needed.** To launch again, run only `.venv/bin/python sender/sender.py`. If you prefer activation, run `source .venv/bin/activate`, then `python sender/sender.py`. Run `deactivate` when done.

To change Python versions, move the old `.venv` aside first. The installer uses `PYTHON` only when creating a new environment. Keep the project folder for as long as you use the Python app.

## 4. Pair and test

1. Turn on Bluetooth on the Mac. Open only one sender and allow Bluetooth access when prompted. Swift scans automatically. In Python, click **Scan**. Select your stick.
2. With the stick powered and idle, hold **BOOT** for three seconds and release. Click **Pair** in the sender within one minute.
3. Enter the **six digits on the stick’s display** in the **macOS Bluetooth dialog**, including leading zeros. Cancel if the stick shows no fresh code. Wait for **Device Connected** in Swift or the ownership confirmation in Python.
4. On the PC, choose a US keyboard layout, turn off Caps Lock, and click in a blank text document. On the Mac, copy `Test42!@#` and click **Secure Paste**. Check every character, especially the symbols.
5. Once the test matches, click the intended password field on a trusted PC, copy the password from your Mac’s password manager, and click **Secure Paste**. Submit the form yourself.

**Next time**, plug the stick into the destination computer. Swift reconnects automatically. In Python, scan and select it again. Both apps share the owner key in macOS Keychain. If you paired in Python, quit it, select the stick in Swift, and click **Use saved key** once.

Python keeps the connection open after pairing or sending. Click **Scan** or quit Python to release the stick before switching apps.

## Which button should I use?

| Action | What happens on the PC |
| --- | --- |
| **Secure Paste** | Types the Mac clipboard once. The stick skips Repeat and flash storage, even with Remember enabled. The previous ordinary Repeat entry stays available. |
| **Paste** | Types the clipboard and makes it available for Repeat. |
| **Type** | Types the sender’s text box and makes it available for Repeat. |
| **Repeat last** or tap **BOOT** while idle | Types the last ordinary Paste or Type again. |
| **Stop** or press **BOOT** while typing | Cancels the remaining keystrokes. Characters already typed stay in place. |

**Remember last text after unplugging** is off by default. Turning it on saves ordinary text to the stick across power cycles. Even when off, ordinary text can be repeated while the stick has power. Use **Secure Paste** for secrets.

## Security and limits

- The firmware requires authenticated Bluetooth LE Secure Connections with a 128-bit key and checks the sender’s owner token. Pairing a new owner requires physical access to BOOT and the displayed passkey. [Firmware and protocol details](firmware/README.md)
- All sends use the same encrypted Bluetooth link. Secure Paste changes what the stick retains. It leaves your Mac clipboard and clipboard history alone. Clear or replace sensitive clipboard contents after use.
- The PC receives ordinary keystrokes. AsciiDrop cannot check focus or protect against a compromised computer. **Tabs can move focus and newlines can submit forms or run commands.** Review text before sending.
- Emoji and accented letters are unsupported. A different keyboard layout can silently change punctuation. If the test string differs, fix the layout before sending a password.

## Troubleshooting

- **No stick in the list** — Check power, quit the other sender, and allow Bluetooth for AsciiDrop or your terminal app under **System Settings → Privacy & Security → Bluetooth**. Reopen the sender and scan again.
- **No fresh code or an old four-digit pairing** — Update the firmware and sender together. Forget the stick under **System Settings → Bluetooth**, then repeat step 4. The old four-digit owner key cannot authorize this firmware.
- **Secure Paste fails** — Update the firmware before retrying. Avoid ordinary Paste for a password. After any interrupted send, check the destination for partial input before trying again.
- **No serial port** — Reconnect to the Mac while holding BOOT and check that the adapter carries data. If `idf.py` is missing, [activate ESP-IDF](https://docs.espressif.com/projects/esp-idf/en/latest/esp32/get-started/linux-macos-start-project.html) again in this window.
- **Swift is too old** — Update Command Line Tools or Xcode and check `swift --version` again.

## Development

Run `.venv/bin/python -m unittest discover -s tests` for the Python protocol tests. The Swift build runs its own checks. Keep [Python](sender/protocol.py), [Swift](swift-client/Sources/AsciiDropMac/Protocol.swift), and [firmware](firmware/main/protocol.h) in sync when changing the protocol.

The default firmware exposes a USB keyboard and a CDC diagnostics port. Back up custom firmware settings before running `set-target` again, since it regenerates the configuration.

## License

AsciiDrop is licensed under the [GNU General Public License v3.0](LICENSE).

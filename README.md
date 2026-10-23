# KeyRelay prototype

KeyRelay is a local-only proof of concept for a Waveshare ESP32-S3-GEEK stick:

```text
Tkinter app on a Mac -- encrypted BLE -- ESP32-S3-GEEK -- USB HID keyboard -- focused app on a PC
```

The target computer needs no companion software. It sees the stick as a normal USB keyboard.

## What is here

- `firmware/` — ESP-IDF C firmware. It follows Espressif's TinyUSB HID example, adds a BLE GATT receiver, a pairing/owner flow, repeat-last text, the BOOT button behavior, LCD status, and a USB CDC diagnostic port for development.
- `sender/` — a user-driven Python/Tkinter Mac app. It scans, claims a device after physical confirmation, gets text from a text box or the clipboard only when clicked, and sends it over BLE.
- `swift-client/` — a separate native SwiftUI macOS client for the same stick; see its README for build and run steps.
- `tests/` — unit tests for the byte protocol shared by the sender and firmware.

This is deliberately an **ASCII / US-keyboard-layout V1**. USB keyboards send key positions, not universal Unicode characters. Emoji and accented characters are rejected before sending.

## Run the Mac sender

Use a virtual environment so its BLE dependency does not alter the Mac's system Python:

```bash
python3 -m venv .venv
source .venv/bin/activate
python -m pip install -r sender/requirements.txt
python sender/sender.py
```

The first scan will make macOS ask for Bluetooth permission. The app does not poll the clipboard; **Paste** reads plain text only when pressed and sends it directly to the stick without showing it in the app.

On macOS, the device ownership token is stored in Keychain. The sender reconnects only long enough to authenticate and transmit one requested action.

## Build the stick firmware

Install the current ESP-IDF tools for macOS using Espressif's installer or VS Code extension. With the EIM installation on this Mac, activate ESP-IDF in each new Terminal window before using `idf.py`:

```bash
source "/Users/ilyapetrov/.espressif/tools/activate_idf_v6.1.sh"
cd firmware
idf.py set-target esp32s3
idf.py build
```

The first build downloads Espressif's open-source `esp_tinyusb` package automatically. Its exact resolved versions are recorded in `firmware/dependencies.lock`; do not add `firmware/managed_components/` to source control.

There is intentionally no custom flashing program in this repository. `idf.py flash` is Espressif's supported wrapper around the maintained open-source `esptool.py` flasher.

## Flash or recover the stick

1. Unplug the stick.
2. Hold its **BOOT** button.
3. While still holding BOOT, plug the stick directly into the development Mac.
4. Release BOOT. The ESP32 ROM downloader appears as a serial port, rather than running the keyboard firmware.
5. Find the port, usually a path beginning with `/dev/cu.usbmodem`:

   ```bash
   ls /dev/cu.usbmodem*
   ```

6. Flash with ESP-IDF:

   ```bash
   cd firmware
   idf.py -p /dev/cu.usbmodemYOUR_PORT flash
   ```

7. Unplug and reconnect normally, without holding BOOT. The stick runs the new firmware.

This recovery route works even when the installed firmware currently appears only as a keyboard. It is not JTAG flashing.

## First pairing and use

1. Flash the firmware and reconnect the stick normally.
2. Hold BOOT for three seconds. The display shows a four-digit pairing code for one minute.
3. Start the sender, click **Scan**, select `KeyRelay`, type the code into **Pairing code shown on stick**, then click **Claim selected**.
4. The stick saves a random owner token; the Mac saves its copy in Keychain.
5. Click **Type** to send the text box contents, or **Paste** to send the current clipboard contents. The stick types immediately into whichever application owns the keyboard focus.

The BOOT button is intentionally simple:

- Short press while idle: type the last received text again.
- Press while typing: stop immediately.
- Hold for three seconds: open the physical pairing window.
- Hold while plugging in: enter ROM download mode for firmware flashing.

## Development USB mode

The development firmware uses a TinyUSB composite device:

```text
KeyRelay Keyboard  +  KeyRelay diagnostics serial port
```

That gives us keyboard behavior and live text logs over the same USB-OTG device stack. It is **not** simultaneous hardware USB Serial/JTAG and USB-OTG: the ESP32-S3 has only one internal USB PHY. The serial diagnostic port is a regular USB CDC interface supplied by TinyUSB.

For a release build, remove the CDC descriptor and its Kconfig setting so the stick enumerates as keyboard-only.

## Security model and current limits

The firmware requires an encrypted BLE GATT connection, a physical one-minute enrollment window, the display code, and the owner token for each typing command. A long physical press is required to replace the owner.

The firmware has now been flashed and starts on the actual board. The display-window configuration was corrected for the Waveshare 240x135 panel; flash this rebuilt image and verify the screen, keyboard enumeration, and BLE typing flow before using it for anything sensitive. Do not use it for passwords, secrets, or unattended typing until that validation is complete.

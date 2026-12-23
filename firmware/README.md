# ESP32-S3-GEEK firmware

This application uses the ESP-IDF TinyUSB HID example as its USB starting point and combines it with a NimBLE GATT server.

## Board wiring used

The Waveshare ESP32-S3-GEEK schematic assigns its onboard peripherals as follows:

- Native USB: GPIO20 D+, GPIO19 D-
- BOOT button: GPIO0, active low
- LCD: MOSI GPIO11, CLK GPIO12, CS GPIO10, DC GPIO8, reset GPIO9, backlight GPIO7

The USB plug is used in USB-OTG device mode. The application defines a composite HID keyboard plus CDC diagnostic interface. The initial build must be tried on real hardware because board revisions and ESP-IDF versions can affect the native USB PHY configuration.

## BLE protocol

The v2 service UUID is `7b6f2d70-278a-4e37-90e0-ae1bc3649a02`. Use the security settings in `sdkconfig.defaults` with ESP-IDF 6.1. Regenerate any older local configuration with `idf.py set-target esp32s3` after backing up custom settings.

1. Hold BOOT for three seconds. For one minute the stick permits pairing and replacement of existing bonds. The stick generates a fresh six-digit Bluetooth passkey when NimBLE requests one. Enter it in macOS.
2. The firmware checks the encrypted, authenticated connection and a stored Secure Connections bond with a 16-byte key. The sender reads the protected status before subscribing or sending credentials. The read returns three bytes representing ready (1), protocol version (2) and whether a fresh claim is available (0 or 1).
3. On that same connection, `CLAIM` carries a new 32-byte owner token. The passkey stays out of application frames. Later connections send `AUTH` with the saved token.
4. `BEGIN` or `BEGIN_SECURE`, ordered `TEXT_CHUNK` writes and `TYPE` transfer bounded ASCII text with a CRC32. Secure Paste bypasses Repeat and storage.

Keep `main/protocol.h`, `sender/protocol.py` and `swift-client/Sources/AsciiDropMac/Protocol.swift` synchronized.

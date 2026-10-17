# ESP32-S3-GEEK firmware

This application uses the ESP-IDF TinyUSB HID example as its USB starting point and combines it with a NimBLE GATT server.

## Board wiring used

The Waveshare ESP32-S3-GEEK schematic assigns its onboard peripherals as follows:

- Native USB: GPIO20 D+, GPIO19 D-
- BOOT button: GPIO0, active low
- LCD: MOSI GPIO11, CLK GPIO12, CS GPIO10, DC GPIO8, reset GPIO9, backlight GPIO7

The USB plug is used in USB-OTG device mode. The application defines a composite HID keyboard plus CDC diagnostic interface. The initial build must be tried on real hardware because board revisions and ESP-IDF versions can affect the native USB PHY configuration.

## BLE protocol

The custom service UUID is `7b6f2d70-278a-4e37-90e0-ae1bc3649a01`. Commands are private to this project, framed in `main/protocol.h`, and are deliberately small:

1. A physical hold opens pairing and shows a four-digit code.
2. `CLAIM` sends that code and a new 32-byte owner token.
3. Every later connection sends `AUTH` with the owner token.
4. `BEGIN`, ordered `TEXT_CHUNK` writes, and `TYPE` send a bounded ASCII payload with a CRC32.

The Mac sender contains matching constants in `sender/protocol.py`. Keep the two files synchronized when changing the protocol.

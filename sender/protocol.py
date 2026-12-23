"""The tiny, versioned BLE protocol shared by the Mac sender and the stick."""

from __future__ import annotations

import binascii
import struct
from collections.abc import Iterator

SERVICE_UUID = "7b6f2d70-278a-4e37-90e0-ae1bc3649a02"
CONTROL_UUID = "7b6f2d71-278a-4e37-90e0-ae1bc3649a02"
TEXT_UUID = "7b6f2d72-278a-4e37-90e0-ae1bc3649a02"
STATUS_UUID = "7b6f2d73-278a-4e37-90e0-ae1bc3649a02"

MAX_TEXT_BYTES = 4096
TEXT_CHUNK_BYTES = 160
OWNER_TOKEN_BYTES = 32

CMD_CLAIM = 0x01
CMD_AUTH = 0x02
CMD_BEGIN = 0x03
CMD_BEGIN_SECURE = 0x08
CMD_TYPE = 0x04
CMD_CANCEL = 0x05
CMD_REPEAT = 0x06
CMD_SET_PERSISTENCE = 0x07

TEXT_CHUNK = 0x10

STATUS_READY = 0x01
STATUS_RECEIVING = 0x02
STATUS_TYPING = 0x03
STATUS_DONE = 0x04
STATUS_ERROR = 0x05
STATUS_PAIRING_OPEN = 0x06
STATUS_PAIRED = 0x07

STATUS_NAMES = {
    STATUS_READY: "Ready",
    STATUS_RECEIVING: "Receiving text",
    STATUS_TYPING: "Typing",
    STATUS_DONE: "Done",
    STATUS_ERROR: "Device error",
    STATUS_PAIRING_OPEN: "Pairing is open",
    STATUS_PAIRED: "Paired",
}

ERROR_NAMES = {
    1: "not paired",
    2: "not authenticated",
    3: "bad message",
    4: "bad text",
    5: "checksum mismatch",
    6: "busy",
}


def validate_ascii_text(text: str) -> bytes:
    """Return printable text as bytes; HID deliberately supports ASCII only."""
    try:
        payload = text.encode("ascii")
    except UnicodeEncodeError as error:
        raise ValueError("AsciiDrop supports ASCII text only; remove emoji or accented characters.") from error

    if not payload:
        raise ValueError("Enter some text first.")
    if len(payload) > MAX_TEXT_BYTES:
        raise ValueError(f"Text is too long ({len(payload)} bytes; maximum is {MAX_TEXT_BYTES}).")
    return payload


def check_link(status: bytes, *, claiming: bool) -> None:
    if status not in (bytes([STATUS_READY, 2, 0]), bytes([STATUS_READY, 2, 1])):
        raise ValueError("Update the stick firmware for LE Secure Connections.")
    if claiming and status[2] != 1:
        raise ValueError("Forget AsciiDrop in macOS Bluetooth settings, hold BOOT and pair again.")


def build_claim(owner_token: bytes) -> bytes:
    if len(owner_token) != OWNER_TOKEN_BYTES:
        raise ValueError("Invalid owner token length.")
    return bytes([CMD_CLAIM]) + owner_token


def build_auth(owner_token: bytes) -> bytes:
    if len(owner_token) != OWNER_TOKEN_BYTES:
        raise ValueError("Invalid owner token length.")
    return bytes([CMD_AUTH]) + owner_token


def build_begin(payload: bytes, *, secure: bool = False) -> bytes:
    return bytes([CMD_BEGIN_SECURE if secure else CMD_BEGIN]) + struct.pack("<HI", len(payload), binascii.crc32(payload) & 0xFFFFFFFF)


def iter_text_chunks(payload: bytes, chunk_size: int = TEXT_CHUNK_BYTES) -> Iterator[bytes]:
    for offset in range(0, len(payload), chunk_size):
        yield bytes([TEXT_CHUNK]) + struct.pack("<H", offset) + payload[offset : offset + chunk_size]


def build_persistence(enabled: bool) -> bytes:
    return bytes([CMD_SET_PERSISTENCE, int(enabled)])


def format_status(value: bytearray) -> str:
    if not value:
        return "Empty device status"
    name = STATUS_NAMES.get(value[0], f"Unknown device status ({value[0]})")
    if len(value) == 3:
        detail = struct.unpack("<H", value[1:])[0]
        if value[0] == STATUS_ERROR:
            return f"Device error: {ERROR_NAMES.get(detail, detail)}"
        return f"{name}: {detail} characters"
    return name

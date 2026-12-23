import unittest

from sender.protocol import (
    CMD_BEGIN,
    OWNER_TOKEN_BYTES,
    TEXT_CHUNK,
    build_auth,
    build_begin,
    build_claim,
    check_link,
    format_status,
    iter_text_chunks,
    validate_ascii_text,
)


class ProtocolTest(unittest.TestCase):
    def test_ascii_validation_and_limit(self) -> None:
        self.assertEqual(validate_ascii_text("Hello\\n"), b"Hello\\n")
        with self.assertRaisesRegex(ValueError, "ASCII"):
            validate_ascii_text("café")

    def test_begin_contains_length_and_crc(self) -> None:
        frame = build_begin(b"hello")
        self.assertEqual(frame[0], CMD_BEGIN)
        self.assertEqual(len(frame), 7)

    def test_secure_begin_requires_a_distinct_command(self) -> None:
        self.assertEqual(build_begin(b"123456789", secure=True), bytes.fromhex("08 09 00 26 39 f4 cb"))

    def test_chunks_preserve_offsets_and_data(self) -> None:
        payload = b"abcdefghij"
        chunks = list(iter_text_chunks(payload, chunk_size=4))
        self.assertEqual([chunk[0] for chunk in chunks], [TEXT_CHUNK, TEXT_CHUNK, TEXT_CHUNK])
        self.assertEqual(b"".join(chunk[3:] for chunk in chunks), payload)
        self.assertEqual([int.from_bytes(chunk[1:3], "little") for chunk in chunks], [0, 4, 8])

    def test_secure_pairing(self) -> None:
        check_link(bytearray([1, 2, 1]), claiming=True)
        check_link(bytes([1, 2, 0]), claiming=False)
        for status in (b"", bytes([1, 0, 0]), bytes([1, 2, 0]), bytes([1, 2, 2])):
            with self.assertRaises(ValueError):
                check_link(status, claiming=True)
        token = bytes(range(OWNER_TOKEN_BYTES))
        self.assertEqual(build_claim(token), bytes([1]) + token)
        with self.assertRaises(ValueError):
            build_claim(b"short")
        self.assertEqual(len(build_auth(bytes(OWNER_TOKEN_BYTES))), OWNER_TOKEN_BYTES + 1)

    def test_error_status_has_a_human_readable_reason(self) -> None:
        self.assertEqual(format_status(bytearray([5, 1, 0])), "Device error: not paired")

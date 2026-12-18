import json
from pathlib import Path
import unittest
from csos_host import protocol

FIXTURES = json.loads(Path(__file__).with_name("records.json").read_text(encoding="utf-8"))
CONTEXT = protocol.RecordContext(0x12345678, 255)


class DesktopRecordTests(unittest.TestCase):
    def test_shared_records_preserve_both_directions_and_all_existing_kinds(self):
        for row in FIXTURES:
            with self.subTest(kind=row["kind"], direction=row["direction"]):
                payload = bytes.fromhex(row["payload"])
                expected = bytes.fromhex(row["header"])
                self.assertEqual(
                    protocol.record_header(
                        ord(row["kind"]), len(payload), row["direction"], CONTEXT
                    ),
                    expected,
                )
                header = protocol.parse_record_header(expected, row["direction"], CONTEXT)
                self.assertEqual(
                    (header.kind, header.size, header.session),
                    (ord(row["kind"]), len(payload), 0x12345678),
                )
                protocol.validate_record(header, payload, row["direction"], CONTEXT)

    def test_bad_header_truncation_identity_reserved_size_and_caps_fail(self):
        for row in FIXTURES:
            head = bytes.fromhex(row["header"])
            for size in range(8):
                with self.assertRaises(protocol.ProtocolError):
                    protocol.parse_record_header(head[:size], row["direction"], CONTEXT)
            for offset in (1, 4):
                bad = bytearray(head)
                bad[offset] ^= 1
                with self.assertRaises(protocol.ProtocolError):
                    protocol.parse_record_header(bytes(bad), row["direction"], CONTEXT)
        for kind, size, direction, caps in (
            ("T", 8205, "host", 127),
            ("O", 14, "host", 127),
            ("E", 4, "host", 127),
            ("c", 8, "client", 127),
            ("c", 7, "client", 255),
            ("c", 8, "host", 255),
            ("c", 8, "client", 1023),
            ("D", 9, "client", 3),
            ("m", 128, "client", 3),
            ("H", 0, "host", 0),
        ):
            with self.assertRaises(protocol.ProtocolError):
                protocol.record_header(
                    ord(kind), size, direction, protocol.RecordContext(0x12345678, caps)
                )

    def test_truncated_or_extra_body_is_never_a_complete_record(self):
        for row in FIXTURES:
            header = protocol.parse_record_header(
                bytes.fromhex(row["header"]), row["direction"], CONTEXT
            )
            payload = bytes.fromhex(row["payload"])
            for body in ([payload[:-1]] if payload else []) + [payload + b"\0"]:
                with self.assertRaises(protocol.ProtocolError):
                    protocol.validate_record(header, body, row["direction"], CONTEXT)

    def test_invalid_values_and_image_dimensions_cannot_be_applied(self):
        invalid = [
            ("client", "K", b"\x02a"),
            ("client", "B", b"\x03\x01"),
            ("client", "Q", b"\x03"),
            ("client", "U", b"\x02"),
            ("client", "A", b"\0" * 4),
            ("client", "u", b"\x01\0\0\0\x01"),
            ("client", "c", (1).to_bytes(8, "little")),
            ("client", "c", (4294967298).to_bytes(8, "little")),
            ("host", "M", b"\x0d"),
            ("host", "M", b"\0x"),
            ("host", "i", b"\x01\0\x02\0\x04"),
        ]
        for direction, kind, payload in invalid:
            with self.subTest(kind=kind), self.assertRaises(protocol.ProtocolError):
                protocol.validate_record(
                    protocol.RecordHeader(ord(kind), len(payload), CONTEXT.session),
                    payload,
                    direction,
                    CONTEXT,
                )
        for row in FIXTURES:
            if row["kind"] not in ("T", "J"):
                continue
            payload = bytearray.fromhex(row["payload"])
            payload[8] += 1
            with self.assertRaises(protocol.ProtocolError):
                protocol.validate_record(
                    protocol.RecordHeader(ord(row["kind"]), len(payload), CONTEXT.session),
                    bytes(payload),
                    "host",
                    CONTEXT,
                )


if __name__ == "__main__":
    unittest.main()

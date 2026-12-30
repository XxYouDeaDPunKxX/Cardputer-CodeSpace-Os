import hmac
import json
from pathlib import Path
import unittest
from csos_host import protocol

FIXTURE = json.loads(Path(__file__).with_name("handshake.json").read_text(encoding="utf-8"))
HELLO = bytes.fromhex(FIXTURE["challenge"])
REPLY = bytes.fromhex(FIXTURE["probe_reply"])


class HandshakeCodecTests(unittest.TestCase):
    def test_shared_challenge_proof_acceptance(self):
        self.assertEqual(protocol.challenge(0x12345678, bytes(range(16)), 127), HELLO)
        for name,role,caps in (("probe",0,0),("desktop",1,3)):
            with self.subTest(role=name):
                request = protocol.parse_reply(HELLO, bytes.fromhex(FIXTURE[name+"_reply"]), "fixture-pin")
                self.assertEqual((request.role, request.capabilities, request.attempt), (role, caps, 7))
                self.assertEqual(protocol.acceptance(HELLO, request, 640, 480, "fixture"),
                                 bytes.fromhex(FIXTURE[name+"_acceptance"]))

    def test_reply_truncation_and_extra_bytes(self):
        for count in range(54):
            with self.subTest(size=count), self.assertRaises(protocol.ProtocolError):
                protocol.parse_reply(HELLO, REPLY[:count], "fixture-pin")
        with self.assertRaises(protocol.ProtocolError):
            protocol.parse_reply(HELLO, REPLY + b"\0", "fixture-pin")

    def test_authentication_binds_every_negotiation_byte(self):
        for offset in range(54):
            bad = bytearray(REPLY); bad[offset] ^= 1
            with self.subTest(offset=offset), self.assertRaises(protocol.ProtocolError):
                protocol.parse_reply(HELLO, bytes(bad), "fixture-pin")
        with self.assertRaises(protocol.ProtocolError):
            protocol.parse_reply(HELLO, REPLY, "wrong-pin")
        for offset in (5, 9, 25):
            bad = bytearray(HELLO); bad[offset] ^= 1
            with self.assertRaises(protocol.ProtocolError):
                protocol.parse_reply(bytes(bad), REPLY, "fixture-pin")

    def signed(self, offset, value):
        prefix = bytearray(REPLY[:22]); prefix[offset:offset+len(value)] = value
        return bytes(prefix) + hmac.digest(b"fixture-pin", HELLO + prefix, "sha256")

    def test_valid_proof_cannot_authorize_invalid_roles_limits_or_probe_actions(self):
        for offset, value in ((5,b"\x02"),(6,b"\0\0"),(8,b"\0\0"),(10,b"\xff\xff\xff\xff"),
                              (14,b"\x01\0\0\0"),(18,b"\0\0\0\0")):
            with self.subTest(offset=offset), self.assertRaises(protocol.ProtocolError):
                protocol.parse_reply(HELLO, self.signed(offset,value), "fixture-pin")

    def test_desktop_requires_negotiated_base_capabilities(self):
        prefix = bytearray(REPLY[:22]); prefix[5]=1; prefix[14]=127; prefix[10:14]=bytes.fromhex("00200000")
        reply = bytes(prefix) + hmac.digest(b"fixture-pin", HELLO + prefix, "sha256")
        request = protocol.parse_reply(HELLO, reply, "fixture-pin")
        self.assertEqual((request.role,request.capabilities), (1,127))
        for caps in (0,1,2,128):
            prefix[14]=caps
            bad = bytes(prefix) + hmac.digest(b"fixture-pin", HELLO + prefix, "sha256")
            with self.assertRaises(protocol.ProtocolError):
                protocol.parse_reply(HELLO, bad, "fixture-pin")

    def test_invalid_configuration_or_monitor_data_never_encodes_acceptance(self):
        request = protocol.parse_reply(HELLO, REPLY, "fixture-pin")
        for width,height,name in ((0,480,"host"),(640,0,"host"),(65536,480,"host"),
                                  (640,480,"a"*64),(640,480,"bad\nname"),(640,480,"nonascii-è")):
            with self.subTest(width=width,height=height,name=name), self.assertRaises(protocol.ProtocolError):
                protocol.acceptance(HELLO,request,width,height,name)
        for pin in ("", "bad\nkey", "x"*65):
            with self.assertRaises(protocol.ProtocolError):
                protocol.parse_reply(HELLO, REPLY, pin)


if __name__ == "__main__":
    unittest.main()

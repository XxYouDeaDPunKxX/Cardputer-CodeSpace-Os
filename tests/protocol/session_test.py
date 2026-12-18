import hmac
import os
import socket
import struct
import subprocess
import threading
import unittest
from unittest.mock import patch
from csos_host import protocol, session


def exact(sock, size):
    result = bytearray()
    while len(result)<size:
        part = sock.recv(size-len(result))
        if not part:
            raise AssertionError("Unexpected EOF")
        result.extend(part)
    return bytes(result)


def reply(hello, role=0, caps=0):
    prefix = b"CSOC\x01"+struct.pack("<BHHIII",role,320,240,8192 if role==1 else 16384,caps,7)
    return prefix+hmac.digest(b"fixture-pin",hello+prefix,"sha256")


class HostHandshakeTests(unittest.TestCase):
    def start(self, provider=None):
        self.client, self.server = socket.socketpair()
        self.client.settimeout(2)
        self.addCleanup(self.client.close); self.addCleanup(self.server.close)
        self.outcome = []
        if provider is None:
            provider = lambda: session.DesktopFacts(640,480,"fixture",127)

        def run():
            try:
                self.outcome.append(session.authenticate(self.server,"fixture-pin",provider))
            except Exception as error:
                self.outcome.append(error)
        self.thread = threading.Thread(target=run,daemon=True)
        self.thread.start()
        self.addCleanup(self.thread.join,2)

    def finish(self):
        self.thread.join(2)
        self.assertFalse(self.thread.is_alive(),"Handshake retained the socket worker")
        self.assertEqual(len(self.outcome),1)
        return self.outcome[0]

    def accepted(self):
        header = exact(self.client,8)
        self.assertEqual(header[:2],b"O\0")
        return header+exact(self.client,struct.unpack_from("<H",header,2)[0])

    def test_segmented_probe_authenticates_then_closes_without_desktop_stream(self):
        self.start(); self.thread.join(.01)
        if not self.thread.is_alive():
            self.assertNotIsInstance(self.outcome[0],Exception,"An available peer must begin the actual handshake")
        hello = exact(self.client,29)
        packet = reply(hello)
        for byte in packet:
            self.client.sendall(bytes([byte]))
        accepted = self.accepted(); self.thread.join(.01)
        self.assertTrue(self.thread.is_alive(),"Keep acceptance readable until the probe closes its side")
        self.client.shutdown(socket.SHUT_WR); result = self.finish()
        self.assertIsInstance(result,session.AuthenticatedSession)
        self.assertEqual((result.request.role,result.request.capabilities,result.request.attempt),(0,0,7))
        self.assertEqual(accepted[4:8],hello[5:9])
        self.assertIsNone(result.socket)
        self.assertEqual(self.server.fileno(),-1)
        self.assertEqual(self.client.recv(1),b"")

    @unittest.skipUnless(os.environ.get("CSOS_PROTOCOL_REPLAY"),"Run tools/test_protocol.py for actual SDK crypto interop")
    def test_actual_cpp_sdk_client_proof_and_acceptance_over_real_socket(self):
        self.start(); hello = exact(self.client,29)
        executable = os.environ["CSOS_PROTOCOL_REPLAY"]
        proof = subprocess.run([executable,"reply",hello.hex()],capture_output=True,text=True,check=True)
        self.client.sendall(bytes.fromhex(proof.stdout.strip()))
        accepted = self.accepted()
        decoded = subprocess.run([executable,"accept",hello.hex(),accepted.hex()],capture_output=True,text=True,check=True)
        self.assertEqual(decoded.stdout.strip(),"640 480 fixture")
        self.client.shutdown(socket.SHUT_WR)
        self.assertIsInstance(self.finish(),session.AuthenticatedSession)
        self.assertEqual(self.client.recv(1),b"")

    def test_bad_proof_and_invalid_negotiation_are_precise_and_closed(self):
        for role in (0,2):
            self.start(); hello = exact(self.client,29)
            packet = bytearray(reply(hello,role))
            if role==0:
                packet[-1] ^= 1
            self.client.sendall(packet)
            self.assertEqual(exact(self.client,2),b"X"+bytes([1 if role==0 else 3]))
            self.assertIsInstance(self.finish(),protocol.ProtocolError)
            self.assertEqual(self.client.recv(1),b"")

    def test_truncated_request_cannot_publish_authentication(self):
        self.start(); hello = exact(self.client,29)
        self.client.sendall(reply(hello)[:-1]); self.client.shutdown(socket.SHUT_WR)
        self.assertEqual(exact(self.client,2),b"X\x03")
        self.assertIsInstance(self.finish(),protocol.ProtocolError)
        self.assertEqual(self.server.fileno(),-1)

    def test_unavailable_desktop_never_returns_accepted(self):
        self.start(lambda: None)
        self.assertEqual(exact(self.client,2),b"X\x05")
        self.assertIsInstance(self.finish(),session.DesktopUnavailable)

    def test_missing_remote_functions_or_lost_desktop_are_not_ready(self):
        self.start(lambda: session.DesktopFacts(640,480,"fixture",0))
        self.assertEqual(exact(self.client,2),b"X\x05")
        self.assertIsInstance(self.finish(),session.DesktopUnavailable)
        facts = iter((session.DesktopFacts(640,480,"fixture",127),None))
        self.start(lambda: next(facts)); hello = exact(self.client,29); self.client.sendall(reply(hello))
        self.assertEqual(exact(self.client,2),b"X\x05")
        self.assertIsInstance(self.finish(),session.DesktopUnavailable)

    def test_desktop_returns_owned_socket_but_no_first_frame_claim(self):
        self.start(); hello = exact(self.client,29); self.client.sendall(reply(hello,1,127))
        self.accepted(); result = self.finish()
        self.assertIsInstance(result,session.AuthenticatedSession)
        self.assertIs(result.socket,self.server)
        self.assertEqual(result.request.role,1)
        self.assertNotEqual(self.server.fileno(),-1)

    def test_probe_cannot_turn_acceptance_into_a_live_session(self):
        self.start(); hello = exact(self.client,29); self.client.sendall(reply(hello))
        self.accepted(); self.client.sendall(b"P")
        self.assertIsInstance(self.finish(),protocol.ProtocolError)
        self.assertEqual(self.client.recv(1),b"")

    def test_slow_partial_request_cannot_extend_absolute_host_deadline(self):
        with patch("csos_host.session.monotonic",side_effect=[100,100,105,111]):
            self.start(); exact(self.client,29); self.client.sendall(b"C")
            self.assertEqual(self.client.recv(1),b"")
            self.assertIsInstance(self.finish(),TimeoutError)

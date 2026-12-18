import errno
import os
import stat
from types import SimpleNamespace
import unittest
from unittest.mock import patch

from csos_host.vhci import VhciController, VhciError


class VhciTests(unittest.TestCase):
    def setUp(self):
        for item in (patch('csos_host.vhci.sys.platform', 'linux'),
                     patch.multiple('csos_host.vhci.os', O_NONBLOCK=0x800,
                                    O_CLOEXEC=0x80000, O_NOFOLLOW=0x20000, create=True)):
            item.start(); self.addCleanup(item.stop)
        self.calls = {}
        for name, value in {'open':47, 'fstat':SimpleNamespace(st_mode=stat.S_IFCHR),
                            'write':2, 'read':b'\xff\x00\x07\x00', 'close':None}.items():
            item = patch('csos_host.vhci.os.' + name, return_value=value)
            self.calls[name] = item.start(); self.addCleanup(item.stop)

    def owner(self):
        result = VhciController.open()
        self.calls['read'].reset_mock(); self.calls['write'].reset_mock()
        return result

    def test_create_notification_index_exact_flags_and_single_idempotent_close(self):
        owner = VhciController.open()
        self.calls['open'].assert_called_once_with('/dev/vhci', os.O_RDWR | 0x800 | 0x80000 | 0x20000)
        self.calls['write'].assert_called_once_with(47, b'\xff\x00')
        self.calls['read'].assert_called_once_with(47, 4)
        self.assertEqual((owner.index, owner.fileno()), (7, 47))
        owner.close(); owner.close()
        self.calls['close'].assert_called_once_with(47)
        with self.assertRaises(VhciError): owner.fileno()

    def test_platform_and_permission_refusal_do_not_allocate_or_close_foreign_fd(self):
        with patch('csos_host.vhci.sys.platform', 'win32'):
            with self.assertRaises(VhciError): VhciController.open()
        self.calls['open'].assert_not_called()
        self.calls['open'].side_effect = PermissionError(errno.EACCES, 'controlled permission denial')
        with self.assertRaises(VhciError): VhciController.open()
        self.calls['close'].assert_not_called()

    def test_non_character_partial_write_and_bad_notice_roll_back_owned_fd(self):
        for mode, written, notice in [(stat.S_IFREG,2,b'\xff\x00\x07\x00'),
                (stat.S_IFCHR,1,b'\xff\x00\x07\x00'), (stat.S_IFCHR,2,b''),
                (stat.S_IFCHR,2,b'\xff\x00\x07'), (stat.S_IFCHR,2,b'\xff\x01\x07\x00'),
                (stat.S_IFCHR,2,b'\xff\x00\xff\xff')]:
            with self.subTest(mode=mode, written=written, notice=notice):
                self.calls['fstat'].return_value = SimpleNamespace(st_mode=mode)
                self.calls['write'].return_value = written
                self.calls['read'].return_value = notice
                self.calls['close'].reset_mock()
                with self.assertRaises(VhciError): VhciController.open()
                self.calls['close'].assert_called_once_with(47)

    def test_creation_read_io_failure_rolls_back(self):
        self.calls['read'].side_effect = OSError(errno.EIO, 'controlled native failure')
        with self.assertRaises(VhciError): VhciController.open()
        self.calls['close'].assert_called_once_with(47)

    def test_owner_allocation_precedes_opening_a_native_descriptor(self):
        with patch.object(VhciController, '__init__', side_effect=MemoryError('controlled allocation failure')):
            with self.assertRaises(MemoryError): VhciController.open()
        self.calls['open'].assert_not_called()

    def test_kernel_commands_and_acl_preserve_complete_bytes(self):
        owner = self.owner()
        for packet in (bytes.fromhex('01030c00'), bytes.fromhex('0201000300aabbcc'),
                       b'\x01\x01\xfc\xff' + bytes(255),
                       b'\x02\x01\x00\x00\x04' + bytes(1024)):
            self.calls['read'].return_value = packet
            self.assertEqual(owner.read_packet(), packet)
        self.calls['read'].assert_called_with(47, 1029)
        owner.close()

    def test_controller_events_and_acl_use_one_complete_write(self):
        owner = self.owner()
        for packet in (bytes.fromhex('040e0401030c00'), bytes.fromhex('0201000300aabbcc'),
                       b'\x04\xff\xff' + bytes(255),
                       b'\x02\x01\x00\xff\x03' + bytes(1023)):
            self.calls['write'].return_value = len(packet)
            self.assertTrue(owner.write_packet(packet))
            self.calls['write'].assert_called_with(47, packet)
        owner.close()

    def test_invalid_caller_packet_never_reaches_native_write(self):
        owner = self.owner()
        for packet in (b'', b'\x04', b'\x04\x0e', b'\x04\x0e\x02\x00',
                       b'\x04\xff\x00\x00', bytes.fromhex('01030c00'), b'\x03\x00\x00\x00',
                       b'\xff\x00', b'\x02\x01\x00\x00\x04' + bytes(1024),
                       b'\x04\xff\x00' * 2, bytearray(b'\x04\xff\x00'), None):
            with self.subTest(packet=packet):
                with self.assertRaises(ValueError): owner.write_packet(packet)
        self.calls['write'].assert_not_called()
        owner.close()

    def test_bad_kernel_packet_faults_owner_until_close(self):
        for packet in (b'', b'\x01', b'\x01\x03\x0c\x01', b'\x01\x03\x0c\x00\x00',
                       b'\x04\xff\x00', b'\x02\x01\x00',
                       b'\x02\x01\x00\x01\x04' + bytes(1025)):
            with self.subTest(packet=packet):
                self.calls['read'].side_effect = None
                self.calls['read'].return_value = b'\xff\x00\x07\x00'
                owner = self.owner()
                self.calls['read'].return_value = packet
                with self.assertRaises(VhciError): owner.read_packet()
                before = self.calls['read'].call_count
                with self.assertRaises(VhciError): owner.read_packet()
                self.assertEqual(self.calls['read'].call_count, before)
                owner.close()

    def test_backpressure_retains_packet_for_retry_and_does_not_close(self):
        owner = self.owner()
        self.calls['read'].side_effect = BlockingIOError(errno.EAGAIN, 'controlled busy')
        self.assertIsNone(owner.read_packet())
        packet = bytes.fromhex('04ff00')
        self.calls['write'].side_effect = BlockingIOError(errno.EAGAIN, 'controlled busy')
        self.assertFalse(owner.write_packet(packet))
        self.calls['write'].side_effect = None; self.calls['write'].return_value = len(packet)
        self.assertTrue(owner.write_packet(packet))
        self.calls['close'].assert_not_called()
        owner.close()

    def test_partial_write_faults_without_retrying_tail(self):
        owner = self.owner(); self.calls['write'].return_value = 1
        with self.assertRaises(VhciError): owner.write_packet(bytes.fromhex('04ff00'))
        with self.assertRaises(VhciError): owner.write_packet(bytes.fromhex('04ff00'))
        self.calls['write'].assert_called_once_with(47, bytes.fromhex('04ff00'))
        owner.close()

    def test_native_io_failure_seals_owner_and_closes_once(self):
        owner = self.owner()
        self.calls['read'].side_effect = OSError(errno.EIO, 'controlled I/O failure')
        with self.assertRaises(VhciError): owner.read_packet()
        with self.assertRaises(VhciError): owner.write_packet(bytes.fromhex('04ff00'))
        self.calls['write'].assert_not_called()
        owner.close(); owner.close()
        self.calls['close'].assert_called_once_with(47)

    def test_linux_close_eintr_discards_fd_without_retry_or_reuse(self):
        owner = self.owner()
        self.calls['close'].side_effect = InterruptedError(errno.EINTR, 'controlled close interruption')
        with self.assertRaises(VhciError): owner.close()
        owner.close()
        self.calls['close'].assert_called_once_with(47)
        with self.assertRaises(VhciError): owner.read_packet()


if __name__ == '__main__':
    unittest.main()

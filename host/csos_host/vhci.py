"""Explicit, single-owner Linux VHCI descriptor; no daemon or radio startup.

BlueZ5.72 emulator/vhci.c and Linux6.8 hci_vhci.c define the native create
exchange and complete H4 packet boundary. A closed fd alone does not establish
BlueZ object removal, peripheral/input cleanup or release of a desktop lease.
"""
import os
import stat
import sys


class VhciError(RuntimeError):
    pass


def _validate(packet, allowed, maximum):
    if not isinstance(packet, bytes) or not 3 <= len(packet) <= maximum:
        raise ValueError('Invalid complete HCI packet size or type')
    kind = packet[0]
    if kind not in allowed:
        raise ValueError('Unexpected HCI packet direction/type')
    if kind == 1:
        expected = 4 + packet[3] if len(packet) >= 4 else 0
    elif kind == 2:
        expected = 5 + int.from_bytes(packet[3:5], 'little') if len(packet) >= 5 else 0
    else:  # HCI event
        expected = 3 + packet[2]
    if len(packet) != expected:
        raise ValueError('Truncated or concatenated HCI packet')


class VhciController:
    def __init__(self, fd):
        self._fd, self._index, self._failed = fd, None, False

    @classmethod
    def open(cls):
        if sys.platform != 'linux':
            raise VhciError('The virtual controller requires Linux')
        owner = cls(None)
        try:
            fd = os.open('/dev/vhci', os.O_RDWR | os.O_NONBLOCK | os.O_CLOEXEC | os.O_NOFOLLOW)
        except OSError as error:
            raise VhciError('Cannot open the native virtual-controller device') from error
        owner._fd = fd
        try:
            if not stat.S_ISCHR(os.fstat(fd).st_mode):
                raise VhciError('The native controller path is not a character device')
            if os.write(fd, b'\xff\x00') != 2:
                raise VhciError('Incomplete native controller creation')
            notice = os.read(fd, 4)
            if len(notice) != 4 or notice[:2] != b'\xff\x00' or notice[2:] == b'\xff\xff':
                raise VhciError('Invalid native controller creation notification')
            owner._index = int.from_bytes(notice[2:], 'little')
            return owner
        except (OSError, VhciError) as error:
            owner.close()
            raise VhciError('Native controller creation failed') from error

    @property
    def index(self):
        return self._index

    def fileno(self):
        if self._fd is None or self._failed:
            raise VhciError('The virtual controller is closed or faulted')
        return self._fd

    def read_packet(self):
        fd = self.fileno()
        try:
            # HCI_MAX_ACL_SIZE1024 + ACL header4 + H4 type1. Linux's
            # opposite-direction VHCI write ceiling includes the type already.
            packet = os.read(fd, 1029)
            _validate(packet, (1, 2), 1029)
            return packet
        except BlockingIOError:
            return None
        except (OSError, ValueError) as error:
            self._failed = True
            raise VhciError('Native controller packet read failed') from error

    def write_packet(self, packet):
        fd = self.fileno()
        _validate(packet, (2, 4), 1028)
        try:
            if os.write(fd, packet) != len(packet):
                raise VhciError('Incomplete native controller packet write')
            return True
        except BlockingIOError:
            return False  # Caller retains the entire immutable packet for retry.
        except (OSError, VhciError) as error:
            self._failed = True
            raise VhciError('Native controller packet write failed') from error

    def close(self):
        if self._fd is None:
            return
        fd, self._fd = self._fd, None
        self._failed = True
        # Linux clears the fd before close can return EINTR. Never retry its
        # integer: it may already identify a different owner's new descriptor.
        try:
            os.close(fd)
        except OSError as error:
            raise VhciError('Native controller close reported an error') from error

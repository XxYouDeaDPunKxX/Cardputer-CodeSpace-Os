"""Owned MSS10.2 and python-xlib0.33 adapters; factories require explicit Linux X display."""

import sys
from threading import RLock
from Xlib import X, XK, display
from Xlib.ext import xtest
from mss import MSS
from .input import KEYSYMS
from .view import Monitor


class DesktopBackendError(RuntimeError):
    def __init__(self, message, resource=None):
        super().__init__(message)
        self.resource = resource


class MssCapture:
    def __init__(self, handle):
        self._handle = handle
        self._lock = RLock()
        self._closed = self._closing = False

    def monitors(self):
        with self._lock:
            self._require_open()
            records = self._handle.monitors
            physical = records[1:] or records
            if not physical or len(physical) > 255:
                raise DesktopBackendError("No bounded physical monitor inventory")
            return tuple(
                Monitor(*(entry[name] for name in ('left', 'top', 'width', 'height')))
                for entry in physical
            )

    def grab(self, region):
        with self._lock:
            self._require_open()
            return self._handle.grab(region)

    def close(self):
        with self._lock:
            if self._closed:
                return True
            self._closing = True
            try:
                self._handle.close()
            except Exception:
                return False
            self._closed = True
            return True

    def _require_open(self):
        if self._closing:
            raise DesktopBackendError("Capture is closing or closed")

    def __enter__(self):
        return self

    def __exit__(self, *args):
        if not self.close():
            raise DesktopBackendError("Capture cleanup is incomplete", self)


class X11Backend:
    def __init__(self, connection):
        self._connection = connection
        self._lock = RLock()
        self._closed = self._closing = False
        self._wheel_down = set()
        self._error = None
        try:
            if not connection.has_extension('XTEST'):
                raise DesktopBackendError("XTEST is unavailable")
            self._root = connection.screen().root
            connection.set_error_handler(self._on_error)
        except Exception as error:
            if not self.close():
                raise DesktopBackendError("Partial input cleanup is incomplete", self) from error
            raise

    def _on_error(self, error, request):
        self._error = error

    def _require_open(self):
        if self._closing:
            raise DesktopBackendError("Input connection is closing or closed")

    def _fake(self, event_type, detail=0, **coordinates):
        self._error = None
        xtest.fake_input(self._connection, event_type, detail, **coordinates)
        self._connection.sync()
        if self._error is not None:
            raise DesktopBackendError("X server rejected input") from self._error

    def key(self, name, down):
        with self._lock:
            self._require_open()
            symbol = ord(name) if len(name) == 1 else XK.string_to_keysym(KEYSYMS.get(name, ''))
            code = self._connection.keysym_to_keycode(symbol) if symbol else 0
            if code:
                self._fake(X.KeyPress if down else X.KeyRelease, code)

    def button(self, button, down):
        with self._lock:
            self._require_open()
            if type(button) is not int or not 0 <= button < 3:
                raise ValueError("Invalid pointer button")
            self._fake(X.ButtonPress if down else X.ButtonRelease, (1, 3, 2)[button])

    def wheel(self, vertical, horizontal):
        with self._lock:
            self._require_open()
            if any(
                type(value) is not int or not -128 <= value <= 127
                for value in (vertical, horizontal)
            ):
                raise ValueError("Invalid wheel delta")
            for button, count in (
                (4 if vertical > 0 else 5, abs(vertical)),
                (7 if horizontal > 0 else 6, abs(horizontal)),
            ):
                for _ in range(count):
                    self._wheel_down.add(button)
                    try:
                        self._fake(X.ButtonPress, button)
                    finally:
                        self._fake(X.ButtonRelease, button)
                        self._wheel_down.discard(button)

    def cursor_pos(self):
        with self._lock:
            self._require_open()
            pointer = self._root.query_pointer()
            return pointer.root_x, pointer.root_y

    def set_cursor(self, x, y):
        with self._lock:
            self._require_open()
            if any(type(value) is not int or not -32768 <= value <= 32767 for value in (x, y)):
                raise ValueError("XTEST coordinates are outside signed16 bounds")
            self._fake(X.MotionNotify, x=x, y=y)

    def release_transient(self):
        with self._lock:
            for button in tuple(self._wheel_down):
                try:
                    self._fake(X.ButtonRelease, button)
                except Exception:
                    continue
                self._wheel_down.remove(button)
            return not self._wheel_down

    def close(self):
        with self._lock:
            if self._closed:
                return True
            self._closing = True
            if not self.release_transient():
                return False
            try:
                self._connection.close()
            except Exception:
                return False
            self._closed = True
            return True


def open_capture(display_name):
    _configuration(display_name)
    return MssCapture(MSS(display=display_name))


def open_input(display_name):
    _configuration(display_name)
    return X11Backend(display.Display(display_name))


def _configuration(display_name):
    if sys.platform != 'linux':
        raise DesktopBackendError("The host runtime requires Linux/X11")
    if (
        not isinstance(display_name, str)
        or not display_name
        or len(display_name) > 128
        or any(ord(char) < 32 or ord(char) > 126 for char in display_name)
    ):
        raise ValueError("An explicit X display name is required")

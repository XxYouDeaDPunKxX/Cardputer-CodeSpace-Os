"""Source host input/controller ownership with checked cleanup.

Source0592cf7 X11Input/Session and csos_touch, derived from CXL0484fabb.
No OS resource is opened here; the actual session owns backend lifetime.
"""

from contextlib import contextmanager
from enum import Enum, auto
from threading import Lock, RLock
import struct
from . import protocol

# Executing X11Input map; the Linux backend consumes the same canonical names.
KEYSYMS = {
    "backspace": "BackSpace",
    "tab": "Tab",
    "enter": "Return",
    "shift": "Shift_L",
    "ctrl": "Control_L",
    "alt": "Alt_L",
    "esc": "Escape",
    "space": "space",
    "page_up": "Prior",
    "page_down": "Next",
    "end": "End",
    "home": "Home",
    "left": "Left",
    "up": "Up",
    "right": "Right",
    "down": "Down",
    "print_screen": "Print",
    "insert": "Insert",
    "delete": "Delete",
    "cmd": "Super_L",
    "menu": "Menu",
    **{f"f{index}": f"F{index}" for index in range(1, 13)},
}


class InputResult(Enum):
    Applied = auto()
    Ignored = auto()
    Refresh = auto()
    ControllerDenied = auto()


class ControllerLease:
    def __init__(self):
        self._lock = Lock()
        self._owner = None

    @property
    def owner(self):
        with self._lock:
            return self._owner

    def claim(self, owner):
        if owner is None:
            return False
        with self._lock:
            if self._owner is None:
                self._owner = owner
            return self._owner is owner

    @contextmanager
    def unclaimed_action(self, owner):
        # View changes do not acquire input ownership. Serialize their native
        # pointer effect against a competing claim for its entire lifetime.
        with self._lock:
            yield self._owner is None or self._owner is owner

    def release(self, owner):
        with self._lock:
            if owner is None or self._owner is not owner:
                return False
            self._owner = None
            return True


class InputSession:
    def __init__(self, context, view, frames, controller, backend, lock=None):
        protocol.record_header(ord('P'), 0, "client", context)
        self._context, self._view, self._frames = context, view, frames
        self._controller, self._backend = controller, backend
        self._lock = RLock() if lock is None else lock
        self._keys, self._buttons = set(), set()
        self._mouse = None
        self._claimed = self._closing = self._closed = False

    def claim(self):
        with self._lock:
            if self._closing or not self._controller.claim(self):
                return False
            self._claimed = True
            return True

    def recenter(self, x, y):
        with self._lock:
            if self._closing:
                return False
            with self._controller.unclaimed_action(self) as allowed:
                if not allowed:
                    return False
                self._backend.set_cursor(x, y)
                self._mouse = None
                return True

    def handle(self, header, payload):
        with self._lock:
            if self._closing:
                return InputResult.Ignored
            protocol.validate_record(header, payload, "client", self._context)
            kind = chr(header.kind)
            if kind not in "KMBWDV":
                raise protocol.ProtocolError("Record does not belong to the input owner")
            if kind == "K" and len(payload) != 2 and payload[1:].decode("ascii") not in KEYSYMS:
                return InputResult.Ignored
            if kind == "V":
                frame, dx, dy = struct.unpack("<Ihh", payload)
                geometry = self._frames.geometry(frame)
                return (
                    InputResult.Applied
                    if geometry is not None
                    and self._view.pan(geometry, dx, dy, dragging=bool(self._buttons))
                    else InputResult.Ignored
                )
            point = None
            if kind == "D":
                frame, x, y, button = struct.unpack("<IHHB", payload)
                geometry = self._frames.geometry(frame)
                if geometry is None:
                    self._view.refresh()
                    return InputResult.Refresh
                point = geometry.touch(x, y)
                if point is None:
                    return InputResult.Ignored
            if kind == "M" and self._view.geometry is None:
                return InputResult.Ignored
            if not self.claim():
                return InputResult.ControllerDenied
            try:
                self._apply(kind, payload, point)
            except Exception:
                # The OS may have accepted a down before reporting an error.
                # Keep its held identity/lease for checked release, no new input.
                self._closing = True
                raise
            return InputResult.Applied

    def _apply(self, kind, payload, point):
        if kind == "K":
            down, name = bool(payload[0]), payload[1:].decode("ascii")
            if down:
                self._keys.add(name)
            self._backend.key(name, down)
            if not down:
                self._keys.discard(name)
        elif kind == "B":
            button, down = payload[0], bool(payload[1])
            if down:
                self._buttons.add(button)
            self._backend.button(button, down)
            if not down:
                self._buttons.discard(button)
        elif kind == "W":
            self._backend.wheel(*struct.unpack("<bb", payload))
        elif kind == "M":
            dx, dy = struct.unpack("<hh", payload)
            self._move(dx / 8, dy / 8)
        else:  # D: one complete click, with the displayed frame's mapping
            button = payload[8]
            self._backend.set_cursor(*point)
            self._mouse = None
            self._buttons.add(button)
            try:
                self._backend.button(button, True)
            finally:
                self._backend.button(button, False)
                self._buttons.discard(button)

    def _move(self, dx, dy):
        geometry = self._view.geometry
        monitor = geometry.monitor
        previous = self._backend.cursor_pos()
        cx, cy = previous
        if self._mouse is None or abs(self._mouse[0] - cx) > 1.5 or abs(self._mouse[1] - cy) > 1.5:
            self._mouse = float(cx), float(cy)
        x, y = self._mouse[0] + dx * geometry.ratio_x, self._mouse[1] + dy * geometry.ratio_y
        self._mouse = (
            min(max(x, monitor.left), monitor.left + monitor.width - 1),
            min(max(y, monitor.top), monitor.top + monitor.height - 1),
        )
        self._backend.set_cursor(round(self._mouse[0]), round(self._mouse[1]))
        self._view.follow_pointer(previous, self._backend.cursor_pos(), dx, dy)

    def close(self, *, release_controller=True):
        with self._lock:
            if self._closed:
                return True
            self._closing = True
            for name in tuple(self._keys):
                try:
                    self._backend.key(name, False)
                except Exception:
                    continue
                self._keys.remove(name)
            for button in tuple(self._buttons):
                try:
                    self._backend.button(button, False)
                except Exception:
                    continue
                self._buttons.remove(button)
            if self._keys or self._buttons:
                return False
            if self._claimed:
                try:
                    if not self._backend.release_transient():
                        return False
                except Exception:
                    return False
                if not release_controller:
                    return False
            if self._claimed and not self._controller.release(self):
                return False
            self._closed = True
            return True

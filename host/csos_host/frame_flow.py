"""Source frame credit/history; announcement is not successful wire delivery."""

from dataclasses import dataclass
from collections import OrderedDict
from threading import Condition
from .view import ViewGeometry


class FrameStateError(RuntimeError):
    pass


@dataclass(frozen=True, eq=False)
class FrameTicket:
    frame: int


class FrameFlow:
    def __init__(self):
        self._condition = Condition()
        self._announced = self._committed = self._acked = 0
        self._pending = None
        self._frames = OrderedDict()
        self._closed = False

    @property
    def announced_frame(self):
        with self._condition:
            return self._announced

    @property
    def committed_frame(self):
        with self._condition:
            return self._committed

    @property
    def fully_acknowledged(self):
        with self._condition:
            return not self._closed and self._acked == self._announced == self._committed

    @property
    def acknowledged_frame(self):
        with self._condition:
            return self._acked

    def begin(self):
        with self._condition:
            if self._closed:
                return None
            if self._pending is not None:
                raise FrameStateError("A frame already has a video producer")
            # Reserve producer ownership before releasing the Condition lock
            # to wait. A second caller cannot replace the blocked producer.
            self._pending = FrameTicket(self._announced + 1)
            self._condition.wait_for(lambda: self._closed or self._announced - self._acked < 2)
            if self._closed:
                return None
            if self._announced == 0xFFFFFFFF:
                self._close_locked()
                raise FrameStateError("Frame identity exhausted; a new session is required")
            return self._pending

    def announce(self, ticket, geometry):
        with self._condition:
            if not self._owns(ticket) or ticket.frame != self._announced + 1:
                raise FrameStateError("Foreign or already announced frame")
            if not isinstance(geometry, ViewGeometry):
                raise ValueError("Expected immutable rendered geometry")
            self._frames[ticket.frame] = geometry
            while len(self._frames) > 128:
                self._frames.popitem(last=False)
            self._announced = ticket.frame

    def commit(self, ticket):
        with self._condition:
            if not self._owns(ticket) or ticket.frame != self._announced:
                raise FrameStateError("Frame was not announced by this producer")
            self._committed = ticket.frame
            self._pending = None

    def abort(self, ticket):
        with self._condition:
            if self._closed:
                return
            if not self._owns(ticket):
                raise FrameStateError("A stale frame cannot abort another producer")
            self._close_locked()

    def discard(self, ticket):
        with self._condition:
            if not self._owns(ticket) or ticket.frame != self._announced + 1:
                raise FrameStateError("Only an unannounced capture can be discarded")
            self._pending = None

    def acknowledge(self, frame):
        with self._condition:
            if self._closed or type(frame) is not int or not self._acked < frame <= self._announced:
                return False
            self._acked = frame
            self._condition.notify_all()
            return True

    def geometry(self, frame):
        with self._condition:
            if self._closed or type(frame) is not int:
                return None
            return self._frames.get(frame)

    def close(self):
        with self._condition:
            self._close_locked()

    def _owns(self, ticket):
        return not self._closed and self._pending is not None and ticket is self._pending

    def _close_locked(self):
        self._closed = True
        self._pending = None
        self._frames.clear()
        self._condition.notify_all()


class ImageAdmission:
    """Two receiver slots, counted cumulatively; independent of displayed F/ACK."""

    def __init__(self):
        self._condition = Condition()
        self._limit = self._sent = 0
        self._closed = False

    def grant(self, limit):
        with self._condition:
            if self._closed:
                return False
            if type(limit) is not int or not 2 <= limit <= 4294967297:
                raise FrameStateError('Invalid image admission limit')
            if limit <= self._limit:
                return False
            if (not self._limit and limit != 2) or limit > self._sent + 2:
                raise FrameStateError('Image admission exceeds receiver capacity')
            self._limit = limit
            self._condition.notify_all()
            return True

    def begin(self):
        with self._condition:
            self._condition.wait_for(lambda: self._closed or self._sent < self._limit)
            if self._closed:
                return False
            if self._sent == 0xFFFFFFFF:
                self._closed = True
                self._condition.notify_all()
                raise FrameStateError('Image identity exhausted; a new session is required')
            self._sent += 1
            return True

    def close(self):
        with self._condition:
            self._closed = True
            self._condition.notify_all()

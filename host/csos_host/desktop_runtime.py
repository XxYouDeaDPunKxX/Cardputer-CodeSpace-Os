"""Owned paired socket pipeline; source0592cf7 Session/CXL0484fabb behavior.

No listener, credentials or desktop resource is opened here. The authenticated
socket and capture transfer to this owner; input backend/controller stay shared.
"""

import select
import socket
import struct
from threading import Event, Lock, RLock, Thread
from time import monotonic
from . import protocol
from .session import AuthenticatedSession
from .frame_flow import FrameFlow, ImageAdmission
from .input import InputSession, InputResult
from .video import VideoProducer, CaptureUnavailable
from .view import DesktopView
from .audio_session import AudioSession
from .pulse_audio import PulseStream


class _Cancelled(Exception):
    pass


class RuntimeSession:
    def __init__(
        self,
        authenticated,
        capture,
        backend,
        controller,
        *,
        stretch,
        fps=5,
        clock=monotonic,
        presence=None,
        regional=False,
        adaptive=False,
        audio_claim=None,
        audio_stream_factory=PulseStream,
        presence_close=None,
        media_observer=None,
    ):
        if (
            not isinstance(authenticated, AuthenticatedSession)
            or authenticated.request.role != 1
            or authenticated.socket is None
            or authenticated.request.capabilities & ~protocol.RUNTIME_DESKTOP_CAPABILITIES
            or (
                authenticated.request.capabilities & protocol.CAP_DUPLEX
                and not callable(audio_claim)
            )
        ):
            raise ValueError('A supported authenticated desktop socket is required')
        if type(fps) is not int or not 0 <= fps <= 254:
            raise ValueError('Invalid configured frame rate')
        self._context = protocol.RecordContext(
            authenticated.session, authenticated.request.capabilities
        )
        protocol.record_header(ord('P'), 0, 'client', self._context)
        self._socket, self._capture = authenticated.socket, capture
        self._clock, self._presence = clock, presence
        self._presence_close = presence_close
        self._state = RLock()
        self._media_observer = media_observer
        self._media = {} if media_observer is not None else None
        self._media_pending = {}
        self._media_sequence = 0
        self._media_drops = 0
        self._media_at = clock() if media_observer is not None else 0
        self._lifetime, self._cleanup_lock, self._send_lock = Lock(), Lock(), Lock()
        self._closing, self._wake = Event(), Event()
        self._images = (
            ImageAdmission() if self._context.capabilities & protocol.IMAGE_ADMISSION else None
        )
        self._frames = FrameFlow()
        self._view = DesktopView(stretch)
        self._input = InputSession(
            self._context, self._view, self._frames, controller, backend, self._state
        )
        self._audio = (
            AudioSession(
                self._context,
                self._send,
                self._send_audio,
                audio_claim,
                lambda error: self._fail('audio', error),
                stream_factory=audio_stream_factory,
                clock=clock,
            )
            if self._context.capabilities & protocol.CAP_DUPLEX
            else None
        )
        self._video = VideoProducer(
            self._context,
            self._view,
            self._frames,
            capture,
            backend,
            self._send,
            self._state,
            clock,
            regional=regional,
            adaptive=adaptive,
            audio_active=(lambda: self._audio.snapshot()['active']) if self._audio else None,
            media_telemetry=media_observer is not None,
            recenter=self._input.recenter,
        )
        self._default_fps, self._fps = fps, 255
        self._reader = None
        self._used = self._running = False
        self._failure = self._reason = None
        self._write_broken = self._goodbye_attempted = False
        self._input_closed = self._capture_closed = self._socket_closed = False
        self._cleanup_complete = False

    @property
    def closed(self):
        return self._closing.is_set()

    @property
    def cleanup_complete(self):
        return self._cleanup_complete

    def owns_controller(self, owner):
        return owner is self._input

    def claim_controller(self):
        return not self.closed and self._input.claim()

    @property
    def failure(self):
        with self._lifetime:
            return self._failure

    def request_close(self, reason=None):
        if reason is not None and (type(reason) is not int or not 0 <= reason <= 5):
            raise ValueError('Invalid close reason')
        with self._lifetime:
            if self._reason is None:
                self._reason = reason
            self._closing.set()
        if self._presence_close is not None:
            self._presence_close()
        self._frames.close()
        self._wake.set()
        if self._images:
            self._images.close()
        if self._audio:
            self._audio.request_close()

    def _fail(self, subsystem, error, reason=None):
        # Exception messages/tracebacks can contain peer data or credentials.
        # Keep a bounded cause label, retaining resource owners separately.
        with self._lifetime:
            if self._failure is None:
                self._failure = f'{subsystem}:{type(error).__name__}'
        self.request_close(reason)

    def _media_add(self, **counts):
        if self._media is None:
            return
        with self._state:
            for key, value in counts.items():
                self._media[key] = self._media.get(key, 0) + value

    def _report_media(self, final=False):
        if self._media is None:
            return
        at = self._clock()
        if not final and at - self._media_at < 3:
            return
        with self._state:
            self._media_sequence += 1
            row = {
                **dict.fromkeys(
                    (
                        'ack_count',
                        'ack_sum_us',
                        'send_lock_us',
                        'write_us',
                        'audio_lock_us',
                        'audio_write_us',
                        'audio_lock_refusals',
                    ),
                    0,
                ),
                **self._media,
                'session': self._context.session,
                'sequence': self._media_sequence,
                'start_us': round(self._media_at * 1000000),
                'end_us': round(at * 1000000),
                'q_applied': self._video.quality,
                'cap_applied': self._fps,
                'pending_frames': len(self._media_pending),
                'observer_drops': self._media_drops,
                'committed_frame': self._frames.committed_frame,
                'acked_frame': self._frames.acknowledged_frame,
                'final': final,
                'cleanup_complete': self.cleanup_complete,
                'failure': self.failure,
            }
            self._media = {}
            self._media_at = at
            row.update(('video_' + key, value) for key, value in self._video.take_media().items())
        if self._audio:
            row['audio'] = self._audio.snapshot()
        try:
            self._media_observer(row)
        except Exception:
            self._media_drops += 1  # Diagnostics must not close a desktop.

    def run(self):
        with self._lifetime:
            if self._used:
                raise RuntimeError('A runtime session runs only once')
            self._used = self._running = True
        try:
            if not self.closed:
                self._socket.setblocking(False)
                self._reader = Thread(target=self._read, name='csos-desktop-reader')
                self._reader.start()
            while not self.closed:
                self._wake.clear()
                started = self._clock()
                with self._state:
                    cap = self._default_fps if self._fps == 255 else self._fps
                try:
                    sent = self._video.step(repair_interval=max(0.04, 1 / cap) if cap else 0.04)
                except CaptureUnavailable:
                    # Source Session.run keeps reader/input/liveness alive
                    # through transient capture errors and retries after500ms.
                    self._closing.wait(0.5)
                    continue
                if sent is None:
                    break
                with self._state:
                    cap = self._default_fps if self._fps == 255 else self._fps
                interval = (1 / cap if cap else 0) if sent else 0.04
                self._wake.wait(max(0.0, interval - (self._clock() - started)))
                self._report_media()
        except Exception as error:
            if not self.closed:
                self._fail('video', error)
        finally:
            self.request_close()
            try:
                self._cleanup()
            finally:
                with self._lifetime:
                    self._running = False
            self._report_media(final=True)
        return self.cleanup_complete and self.failure is None

    def _ready(self, *, write, deadline, goodbye=False):
        while goodbye or not self.closed:
            remaining = deadline - self._clock()
            if remaining <= 0:
                raise TimeoutError('Desktop record deadline expired')
            readable, writable, _ = select.select(
                [] if write else [self._socket],
                [self._socket] if write else [],
                [],
                min(0.1, remaining),
            )
            if writable if write else readable:
                return
        raise _Cancelled()

    def _exact(self, size, deadline):
        data = bytearray()
        while len(data) < size:
            self._ready(write=False, deadline=deadline)
            try:
                part = self._socket.recv(size - len(data))
            except BlockingIOError:
                continue
            if not part:
                raise ConnectionError('Desktop peer closed')
            data.extend(part)
        return bytes(data)

    def _write(self, data, deadline, *, goodbye=False):
        remaining = memoryview(data)
        while remaining:
            self._ready(write=True, deadline=deadline, goodbye=goodbye)
            try:
                count = self._socket.send(remaining)
            except BlockingIOError:
                continue
            if count <= 0:
                raise ConnectionError('Desktop send made no progress')
            remaining = remaining[count:]

    def _send(self, data):
        if self._images and data[0] in (ord('T'), ord('J'), ord('b')):
            if not self._images.begin():
                raise _Cancelled()
        started = self._clock() if self._media is not None else 0
        with self._send_lock:
            acquired = self._clock() if self._media is not None else 0
            if self._media is not None and data[0] == ord('F'):
                with self._state:
                    self._media_pending[struct.unpack_from('<I', data, 8)[0]] = acquired
            try:
                self._write(data, self._clock() + 10)
            except Exception:
                self._write_broken = True
                raise
            finally:
                if self._media is not None:
                    self._media_add(
                        send_lock_us=round((acquired - started) * 1000000),
                        write_us=round((self._clock() - acquired) * 1000000),
                    )

    def _read(self):
        try:
            while not self.closed:
                deadline = self._clock() + 10
                header = protocol.parse_record_header(
                    self._exact(8, deadline), 'client', self._context
                )
                payload = self._exact(header.size, deadline)
                protocol.validate_record(header, payload, 'client', self._context)
                self._dispatch(header, payload)
        except Exception as error:
            if not self.closed:
                self._fail('receive', error)

    def _send_audio(self, data):
        started = self._clock() if self._media is not None else 0
        if not self._send_lock.acquire(timeout=0.02):
            if self._media is not None:
                self._media_add(
                    audio_lock_us=round((self._clock() - started) * 1000000), audio_lock_refusals=1
                )
            return False
        acquired = self._clock() if self._media is not None else 0
        try:
            if self.closed:
                return False
            try:
                self._write(data, self._clock() + 10)
            except Exception as error:
                self._write_broken = True
                if not self.closed:
                    self._fail('audio-send', error)
                return False
            return True
        finally:
            self._send_lock.release()
            if self._media is not None:
                self._media_add(
                    audio_lock_us=round((acquired - started) * 1000000),
                    audio_write_us=round((self._clock() - acquired) * 1000000),
                )

    def _dispatch(self, header, payload):
        kind = chr(header.kind)
        if kind == 'c' and self._images:
            self._images.grant(struct.unpack('<Q', payload)[0])
            return
        if self._audio and kind in 'aUum':
            if not self.closed:
                self._audio.handle(header, payload)
            return
        with self._state:
            if self.closed:
                return
            if kind in 'KMBWZQNRCDVL':
                self._video.note_input()
            if kind in 'KMBWDV':
                if self._input.handle(header, payload) == InputResult.ControllerDenied:
                    self._fail('controller', PermissionError(), 4)
            elif kind == 'A':
                frame = struct.unpack('<I', payload)[0]
                if self._frames.acknowledge(frame):
                    self._video.acknowledged()
                    if self._media is not None:
                        at = self._clock()
                        for pending in tuple(self._media_pending):
                            if pending <= frame:
                                self._media_add(
                                    ack_count=1,
                                    ack_sum_us=round(
                                        (at - self._media_pending.pop(pending)) * 1000000
                                    ),
                                )
                return
            elif kind == 'P':
                if self._presence is not None:
                    self._presence()
                return
            elif kind == 'Z':
                self._view.zoom(struct.unpack('<b', payload)[0])
            elif kind == 'Q':
                self._video.set_quality(payload[0])
            elif kind == 'N':
                self._view.next_monitor()
            elif kind == 'R':
                self._view.refresh()
            elif kind == 'C':
                self._view.set_cursor_visible(bool(payload[0]))
            elif kind == 'L':
                self._fps = payload[0]
            elif kind == 'Y':
                self._video.activate_lossless(payload[0])
            else:
                raise protocol.ProtocolError('Record has no negotiated owner')
        self._wake.set()

    def retry_cleanup(self):
        with self._lifetime:
            if self._running or not self.closed:
                return False
        return self._cleanup()

    def _cleanup(self):
        # Only the run owner reaches here until production stops. External
        # retries serialize, never start another producer or replay old input.
        with self._cleanup_lock:
            audio_closed = self._audio is None or self._audio.close()
            self._input_closed = self._input.close(release_controller=audio_closed)
            if self._reason is not None and not self._goodbye_attempted:
                self._goodbye_attempted = True
                if not self._write_broken:
                    deadline = self._clock() + 0.5
                    if self._send_lock.acquire(timeout=0.5):
                        try:
                            payload = bytes([self._reason])
                            header = protocol.record_header(ord('X'), 1, 'host', self._context)
                            self._write(header + payload, deadline, goodbye=True)
                        except (OSError, _Cancelled):
                            pass
                        finally:
                            self._send_lock.release()
            if not self._socket_closed:
                try:
                    self._socket.shutdown(socket.SHUT_RDWR)
                except OSError:
                    pass
            if self._reader is not None and self._reader.ident is not None:
                self._reader.join(0.5)
                if self._reader.is_alive():
                    return False
            if not self._capture_closed:
                try:
                    self._capture_closed = self._capture.close() is True
                except Exception:
                    pass
            if not self._socket_closed:
                try:
                    self._socket.close()
                    self._socket_closed = True
                except OSError:
                    pass
            self._cleanup_complete = (
                audio_closed and self._input_closed and self._capture_closed and self._socket_closed
            )
            return self._cleanup_complete

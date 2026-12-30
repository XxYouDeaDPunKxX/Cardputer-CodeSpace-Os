"""Executing Linux service ownership, replacing source0592cf7 wss_service cxl.

The paired TCP endpoint stays loopback-only behind the separate authenticated
WebSocket bridge. No legacy config, display, credentials or runtime is imported.
"""

from dataclasses import dataclass, field
import json
from pathlib import Path
import socket
from threading import Event, Lock, Thread
from . import protocol
from .session import authenticate, DesktopFacts, DesktopUnavailable
from .desktop_runtime import RuntimeSession
from .input import ControllerLease
from .linux_desktop import open_capture, open_input
from .pulse_audio import PulseStream


@dataclass(frozen=True)
class HostConfig:
    display: str
    desktop_pin: str = field(repr=False)
    fps: int = 5
    stretch: bool = True
    regional_video: bool = False
    adaptive_rectangles: bool = False
    media_telemetry: bool = False

    def __post_init__(self):
        protocol._ascii(self.display, 128, required=True)
        protocol._ascii(self.desktop_pin, 64, required=True)
        if type(self.fps) is not int or not 0 <= self.fps <= 254 or type(self.stretch) is not bool:
            raise ValueError('Invalid host video configuration')
        if (
            type(self.regional_video) is not bool
            or type(self.adaptive_rectangles) is not bool
            or type(self.media_telemetry) is not bool
        ):
            raise ValueError('Invalid source regional video options')

    @classmethod
    def from_dict(cls, data):
        if (
            not isinstance(data, dict)
            or set(data)
            - {
                'version',
                'display',
                'desktop_pin',
                'fps',
                'stretch',
                'regional_video',
                'adaptive_rectangles',
                'media_telemetry',
            }
            or not {'version', 'display', 'desktop_pin'} <= data.keys()
            or type(data['version']) is not int
            or data['version'] != 1
        ):
            raise ValueError('A fresh version1 host configuration is required')
        return cls(
            data['display'],
            data['desktop_pin'],
            data.get('fps', 5),
            data.get('stretch', True),
            data.get('regional_video', False),
            data.get('adaptive_rectangles', False),
            data.get('media_telemetry', False),
        )


def load_config(path):
    def unique(pairs):
        result = {}
        for key, value in pairs:
            if key in result:
                raise ValueError('Duplicate host configuration field')
            result[key] = value
        return result

    return HostConfig.from_dict(
        json.loads(Path(path).read_text(encoding='utf-8'), object_pairs_hook=unique)
    )


@dataclass(eq=False)
class _Connection:
    socket: object
    thread: object = None
    capture: object = None
    presence: object = None
    runtime: object = None
    socket_closed: bool = False
    capture_closed: bool = False


class DesktopServer:
    def __init__(
        self,
        config,
        *,
        capture_factory=open_capture,
        input_factory=open_input,
        audio_stream_factory=PulseStream,
        presence_factory=None,
    ):
        if not isinstance(config, HostConfig):
            raise ValueError('Validated host configuration is required')
        self._config = config
        self._capture_factory, self._input_factory = capture_factory, input_factory
        self._audio_stream_factory = audio_stream_factory
        self._audio_owner = None
        self._presence_factory = presence_factory
        self._controller = ControllerLease()
        self._closing = Event()
        self._lock, self._cleanup_lock = Lock(), Lock()
        self._entries = set()
        self._backend = self._listener = None
        self._backend_closed = self._listener_closed = False
        self._running = self._used = self._cleanup_complete = False
        self._failure = None

    @property
    def cleanup_complete(self):
        return self._cleanup_complete

    @property
    def failure(self):
        with self._lock:
            return self._failure

    def request_close(self):
        self._closing.set()
        with self._lock:
            entries = tuple(self._entries)
        for entry in entries:
            if entry.runtime is not None:
                entry.runtime.request_close()
            elif not entry.socket_closed:
                try:
                    entry.socket.shutdown(socket.SHUT_RDWR)
                except OSError:
                    pass

    def _fail(self, label):
        with self._lock:
            if self._failure is None:
                self._failure = label
        self.request_close()

    def _claim_audio(self, entry):
        # Source exclusive replacement, gated by full desktop cleanup. The
        # requesting audio worker waits; neither input reader performs PCM.
        with self._lock:
            if self._closing.is_set():
                return False
            previous = self._audio_owner
            entries = tuple(self._entries)
        holder = self._controller.owner
        blocked = False
        for other in entries:
            runtime = other.runtime
            if (
                other is not entry
                and runtime is not None
                and not runtime.cleanup_complete
                and (other is previous or runtime.owns_controller(holder) or runtime.closed)
            ):
                runtime.request_close(2)
                blocked = True
        if blocked or not entry.runtime.claim_controller():
            return False
        with self._lock:
            if self._closing.is_set():
                return False
            self._audio_owner = entry
            return True

    def run(self, listener, *, stop_requested=lambda: False):
        with self._lock:
            if self._used:
                raise RuntimeError('A desktop server runs only once')
            self._used = self._running = True
        self._listener = listener
        try:
            if listener.getsockname()[0] != '127.0.0.1':
                raise ValueError('The desktop listener must use IPv4 loopback')
            listener.settimeout(0.1)
            if stop_requested():
                self.request_close()
            if not self._closing.is_set():
                try:
                    self._backend = self._input_factory(self._config.display)
                except Exception as error:
                    self._backend = getattr(error, 'resource', None)
                    raise
            while not self._closing.is_set():
                if stop_requested():
                    self.request_close()
                    break
                self._reap()
                try:
                    connection, _ = listener.accept()
                except TimeoutError:
                    continue
                try:
                    connection.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
                except OSError:
                    connection.close()
                    continue
                entry = _Connection(connection)
                entry.thread = Thread(target=self._serve, args=(entry,), name='csos-desktop-client')
                with self._lock:
                    self._entries.add(entry)
                entry.thread.start()
        except Exception as error:
            if not self._closing.is_set():
                self._fail(f'startup:{type(error).__name__}')
        finally:
            self.request_close()
            try:
                self._cleanup()
            finally:
                with self._lock:
                    self._running = False
        return self.cleanup_complete and self.failure is None

    def _serve(self, entry):
        try:
            try:
                entry.capture = self._capture_factory(self._config.display)
            except Exception as error:
                entry.capture = getattr(error, 'resource', None)
                # The existing handshake owner emits the bounded early X5;
                # no challenge or fabricated facts are produced on failure.
                authenticate(
                    entry.socket,
                    self._config.desktop_pin,
                    lambda: None,
                    cancelled=self._closing.is_set,
                )
                return
            if self._closing.is_set():
                return

            def facts():
                try:
                    monitors = entry.capture.monitors()
                    self._backend.cursor_pos()  # Read-only X11 availability; no controller/input event.
                    if not monitors or len(monitors) > 255:
                        raise DesktopUnavailable('No monitors')
                    name = socket.gethostname()[:63]
                    protocol._ascii(name, 63)
                    return DesktopFacts(
                        monitors[0].width, monitors[0].height, name, 63 | protocol.IMAGE_ADMISSION | protocol.CAP_PACKED_LOSSLESS
                    )
                except Exception as error:
                    raise DesktopUnavailable('Linux desktop is unavailable') from error

            authenticated = authenticate(
                entry.socket, self._config.desktop_pin, facts, cancelled=self._closing.is_set
            )
            if authenticated.socket is None:
                entry.socket_closed = True
                return
            if self._presence_factory is not None:
                entry.presence = self._presence_factory()
            runtime = RuntimeSession(
                authenticated,
                entry.capture,
                self._backend,
                self._controller,
                stretch=self._config.stretch,
                fps=self._config.fps,
                regional=self._config.regional_video,
                adaptive=self._config.adaptive_rectangles,
                audio_claim=lambda: self._claim_audio(entry),
                audio_stream_factory=self._audio_stream_factory,
                presence=entry.presence,
                media_observer=(
                    lambda row: print(
                        '[HOST_MEDIA] ' + json.dumps(row, separators=(',', ':')), flush=True
                    )
                )
                if self._config.media_telemetry
                else None,
                presence_close=entry.presence.close if entry.presence is not None else None,
            )
            with self._lock:
                entry.runtime = runtime
            if self._closing.is_set():
                runtime.request_close()
            success = runtime.run()
            print(
                '[HOST_SESSION] '
                + json.dumps(
                    dict(
                        session=authenticated.session,
                        success=success,
                        cleanup_complete=runtime.cleanup_complete,
                        failure=runtime.failure,
                    ),
                    separators=(',', ':'),
                ),
                flush=True,
            )
        except (protocol.ProtocolError, OSError):
            pass  # Peer refusal/loss or unavailable desktop is not service readiness.
        except Exception as error:
            self._fail(f'worker:{type(error).__name__}')
        finally:
            if not self._close_entry(entry):
                self._fail('cleanup:Incomplete')

    def _close_entry(self, entry):
        if entry.presence is not None:
            entry.presence.close()
        if entry.runtime is not None:
            return entry.runtime.cleanup_complete
        if not entry.capture_closed:
            try:
                entry.capture_closed = entry.capture is None or entry.capture.close() is True
            except Exception:
                pass
        if not entry.socket_closed:
            try:
                entry.socket.close()
                entry.socket_closed = True
            except OSError:
                pass
        return entry.capture_closed and entry.socket_closed

    def _reap(self):
        with self._lock:
            # Removal follows actual thread termination. Shared input cannot
            # close while a worker still has permission to use it.
            for entry in tuple(self._entries):
                complete = (
                    entry.runtime.cleanup_complete
                    if entry.runtime is not None
                    else entry.capture_closed and entry.socket_closed
                )
                if complete and not entry.thread.is_alive():
                    self._entries.remove(entry)
                    if self._audio_owner is entry:
                        self._audio_owner = None

    def retry_cleanup(self):
        with self._lock:
            if self._running or not self._used or not self._closing.is_set():
                return False
        return self._cleanup()

    def _cleanup(self):
        with self._cleanup_lock:
            if not self._listener_closed:
                try:
                    self._listener.close()
                    self._listener_closed = True
                except OSError:
                    pass
            with self._lock:
                entries = tuple(self._entries)
            for entry in entries:
                if entry.thread.ident is not None:
                    entry.thread.join(0.5)
                    if entry.thread.is_alive():
                        continue
                if entry.runtime is not None:
                    entry.runtime.retry_cleanup()
                else:
                    self._close_entry(entry)
            self._reap()
            with self._lock:
                pending = bool(self._entries)
            if not pending and not self._backend_closed:
                try:
                    self._backend_closed = self._backend is None or self._backend.close() is True
                except Exception:
                    pass
            self._cleanup_complete = not pending and self._backend_closed and self._listener_closed
            return self._cleanup_complete

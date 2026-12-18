"""Executing0592cf7 duplex profile/session workers, with checked generation ownership."""

import queue
import secrets
import struct
from threading import Event, Lock, RLock, Thread, current_thread
from time import monotonic
from . import protocol
from .audio_signal import AudioCodec
from .pulse_audio import PulseStream, PulseError


class AudioSession:
    def __init__(
        self,
        context,
        send,
        send_audio,
        claim,
        on_failure,
        *,
        stream_factory=PulseStream,
        clock=monotonic,
    ):
        protocol.record_header(ord('a'), 1, 'client', context)
        self._context, self._send, self._send_audio = context, send, send_audio
        self._claim, self._on_failure, self._stream_factory, self._clock = (
            claim,
            on_failure,
            stream_factory,
            clock,
        )
        self._state, self._cleanup = RLock(), Lock()
        self._stop, self._wake, self._ready_event = Event(), Event(), Event()
        self._queue = queue.Queue(8)
        self._threads = []
        self._monitor = self._microphone = self._codec = None
        self._started = self._ready = self._playback = self._wanted = self._pcm_ready = (
            self._active
        ) = False
        self._token = self._epoch = self._generation = 0
        self._sequence = None
        self._drops = self._gaps = self._up = self._down = self._down_drops = 0
        self._monitor_drop_blocks = self._send_drop_blocks = 0

    def _record(self, kind, payload):
        if self._stop.is_set():
            return
        self._send(protocol.record_header(ord(kind), len(payload), 'host', self._context) + payload)

    def snapshot(self):
        with self._state:
            return dict(
                negotiated=self._ready,
                playback=self._playback,
                wanted=self._wanted,
                pcm_ready=self._pcm_ready,
                active=self._active,
                token=self._token,
                epoch=self._epoch,
                drops=self._drops,
                gaps=self._gaps,
                up=self._up,
                down=self._down,
                down_drops=self._down_drops,
                monitor_drop_blocks=self._monitor_drop_blocks,
                send_drop_blocks=self._send_drop_blocks,
                monitor_drop_samples=240 * self._monitor_drop_blocks,
                send_drop_samples=240 * self._send_drop_blocks,
            )

    def _clear(self):
        while True:
            try:
                self._queue.get_nowait()
            except queue.Empty:
                return

    def handle(self, header, payload):
        protocol.validate_record(header, payload, 'client', self._context)
        kind = chr(header.kind)
        reply = None
        if kind not in 'aUum':
            raise protocol.ProtocolError('Record does not belong to audio')
        with self._state:
            if self._stop.is_set():
                return False
            if kind == 'a':
                if payload != b'\x05':
                    reply = ('a', struct.pack('<BHH', 5, 12000, 0))
                elif self._ready:
                    reply = ('a', struct.pack('<BHH', 5, 12000, self._token))
                elif not self._started:
                    self._started = True
                    try:
                        for target, name in (
                            (self._output, 'csos-audio-output'),
                            (self._input, 'csos-audio-input'),
                        ):
                            thread = Thread(target=self._run, args=(target,), name=name)
                            self._threads.append(thread)
                            thread.start()
                    except Exception:
                        self.request_close()
                        raise
            elif kind == 'U':
                self._playback = self._ready and bool(payload[0])
                if not self._playback:
                    self._active = False
            elif kind == 'u' and self._ready:
                token, epoch, on = struct.unpack('<HHB', payload)
                if token != self._token or epoch < self._epoch:
                    return True
                if epoch == self._epoch:
                    if bool(on) == self._wanted or on:
                        return True
                self._epoch = epoch
                self._wanted = bool(on)
                self._pcm_ready = False
                self._sequence = None
                self._generation += 1
                self._clear()
                self._wake.set()
                if on:
                    reply = ('i', struct.pack('<HHB', token, epoch, 1))
            elif kind == 'm' and self._ready:
                token, epoch, sequence = struct.unpack_from('<HHI', payload)
                if not self._wanted or token != self._token or epoch != self._epoch:
                    return True
                if self._sequence is not None:
                    if sequence <= self._sequence:
                        return True
                    if sequence != self._sequence + 1:
                        self._gaps += 1
                self._sequence = sequence
                try:
                    self._queue.put_nowait((self._clock(), self._generation, bytes(payload[8:])))
                except queue.Full:
                    self._drops += 1
                self._wake.set()
        if reply:
            self._record(*reply)
        return True

    def request_close(self):
        with self._state:
            if not self._stop.is_set():
                self._generation += 1
                self._clear()
            self._stop.set()
            self._wake.set()
            self._ready_event.set()
            self._ready = self._wanted = self._playback = self._pcm_ready = self._active = False

    def _fatal(self, error):
        self.request_close()
        self._on_failure(error)

    def _run(self, target):
        try:
            target()
        except Exception as error:
            self._fatal(error)

    def _dispose(self, name):
        stream = getattr(self, name)
        if stream is None:
            return True
        if not stream.close():
            self._fatal(PulseError('PCM cleanup incomplete'))
            return False
        with self._state:
            setattr(self, name, None)
        return True

    def _output(self):
        while not self._stop.is_set() and not self._claim():
            self._stop.wait(0.02)
        if self._stop.is_set():
            return
        codec = AudioCodec()
        with self._state:
            if self._stop.is_set():
                return
            self._codec = codec
            self._token = secrets.randbelow(65535) + 1
            self._ready = True
            token = self._token
        self._record('a', struct.pack('<BHH', 5, 12000, token))
        self._ready_event.set()
        while not self._stop.is_set():
            try:
                self._monitor = self._stream_factory('monitor')
                if not self._monitor.start():
                    raise PulseError('Monitor start failed')
                observed_drops = 0
                while not self._stop.is_set():
                    pcm = self._monitor.read()
                    if pcm is None:
                        continue
                    with self._state:
                        skipped = self._monitor.dropped_blocks - observed_drops
                        self._down_drops += skipped
                        self._monitor_drop_blocks += skipped
                        observed_drops = self._monitor.dropped_blocks
                        wanted = self._playback
                    sent = False
                    if wanted:
                        payload = b'\xf0\x00' + codec.encode(pcm)
                        sent = self._send_audio(
                            protocol.record_header(ord('S'), len(payload), 'host', self._context)
                            + payload
                        )
                    with self._state:
                        self._active = bool(sent) and self._playback and not self._stop.is_set()
                        if sent:
                            self._down += 240
                        elif wanted:
                            self._down_drops += 1
                            self._send_drop_blocks += 1
            except (PulseError, OSError, ValueError):
                pass
            finally:
                with self._state:
                    self._active = False
                disposed = self._dispose('_monitor')
            if not disposed:
                return
            self._stop.wait(0.5)

    def _status(self, generation, token, epoch, status):
        with self._state:
            if generation != self._generation:
                return
        self._record('i', struct.pack('<HHB', token, epoch, status))

    def _write_capture_packet(self, packet, generation, pulse_ready):
        at, packet_generation, encoded = packet
        pcm = self._codec.decode(encoded)
        with self._state:
            if (
                packet_generation != generation
                or generation != self._generation
                or not self._wanted
            ):
                return False
            if self._clock() - at > 0.12:
                self._drops += 1
                return False
            if not self._microphone.write(pcm):
                self._drops += 1
                return False
            self._up += 120
            ready = pulse_ready
            self._pcm_ready = ready
        return ready

    def _input(self):
        while not self._stop.is_set() and not self._ready_event.wait(0.02):
            pass
        generation = -1
        acknowledged = pulse_ready = False
        next_probe = started = 0
        try:
            while not self._stop.is_set():
                with self._state:
                    current, on, token, epoch = (
                        self._generation,
                        self._wanted,
                        self._token,
                        self._epoch,
                    )
                if generation != current or not on:
                    if not self._dispose('_microphone'):
                        return
                    if generation != current:
                        generation = current
                        acknowledged = pulse_ready = False
                        started = self._clock()
                        next_probe = 0
                        if not on and epoch:
                            self._status(generation, token, epoch, 0)
                if not on:
                    self._wake.wait(0.02)
                    self._wake.clear()
                    continue
                try:
                    if self._microphone is None:
                        self._microphone = self._stream_factory('microphone', token, epoch)
                        if not self._microphone.start():
                            raise PulseError('Microphone start failed')
                    if not pulse_ready and self._clock() >= next_probe:
                        pulse_ready = self._microphone.ready()
                        next_probe = self._clock() + 0.1
                        if not pulse_ready and self._clock() - started > 3:
                            raise PulseError('Pulse stream unavailable')
                    with self._state:
                        if generation != self._generation or not self._wanted:
                            continue
                        # Do not let an old generation's blocking get consume
                        # the first packet of a newer capture after stop/start.
                        try:
                            packet = self._queue.get_nowait()
                        except queue.Empty:
                            packet = None
                    if packet is None:
                        self._wake.wait(0.02)
                        self._wake.clear()
                        continue
                    ready = self._write_capture_packet(packet, generation, pulse_ready)
                    if ready and not acknowledged:
                        self._status(generation, token, epoch, 2)
                        acknowledged = True
                except (PulseError, OSError, ValueError):
                    if not self._dispose('_microphone'):
                        return
                    with self._state:
                        if generation != self._generation:
                            continue
                        self._wanted = self._pcm_ready = False
                    self._status(generation, token, epoch, 3)
        finally:
            self._dispose('_microphone')

    def close(self):
        self.request_close()
        with self._cleanup:
            for thread in self._threads:
                if thread is current_thread():
                    return False
                if thread.ident is not None:
                    thread.join(0.5)
            if any(thread.is_alive() for thread in self._threads):
                return False
            monitor = self._dispose('_monitor')
            microphone = self._dispose('_microphone')
            return monitor and microphone

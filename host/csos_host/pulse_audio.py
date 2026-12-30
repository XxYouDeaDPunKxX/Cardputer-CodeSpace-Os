"""Executing0592cf7 csos_audio PCM processes, with checked retained ownership.

One audio worker serializes each instance. No daemon/default/module changes,
thread, socket or process on construction/import. Pulse stream presence alone
does not prove current microphone PCM delivery; the session combines those facts.
"""

import json
import os
import select
import subprocess


class PulseError(RuntimeError):
    pass


class PulseStream:
    def __init__(self, kind, token=0, epoch=0):
        if (
            kind not in ('monitor', 'microphone')
            or (kind == 'monitor' and (token != 0 or epoch != 0))
            or (
                kind == 'microphone'
                and (
                    type(token) is not int
                    or type(epoch) is not int
                    or not 1 <= token <= 65535
                    or not 1 <= epoch <= 65535
                )
            )
        ):
            raise ValueError('Invalid source PCM stream identity')
        self._kind = kind
        self._name = f'CSOS_MIC_{token}_{epoch}' if kind == 'microphone' else None
        self._process = None
        self._pipes = []
        self._buffer = bytearray()
        self._used = self._failed = self._stopping = self._reaped = False
        self.dropped_blocks = 0

    def start(self):
        if self._used or self._stopping:
            return False
        self._used = True
        monitor = self._kind == 'monitor'
        command = ['parec' if monitor else 'pacat']
        if not monitor:
            command.append('--playback')
        command += [
            '--raw',
            '--format=s16le',
            '--rate=12000',
            '--channels=1',
            '--latency-msec=40' if monitor else '--latency-msec=30',
            '--process-time-msec=10',
        ]
        if not monitor:
            command.append('--stream-name=' + self._name)
        command.append('--device=csos_output.monitor' if monitor else '--device=csos_mic_feed')
        try:
            self._process = subprocess.Popen(
                command,
                stdin=subprocess.DEVNULL if monitor else subprocess.PIPE,
                stdout=subprocess.PIPE if monitor else subprocess.DEVNULL,
                stderr=subprocess.DEVNULL,
                bufsize=0,
            )
            self._pipes = [
                pipe for pipe in (self._process.stdin, self._process.stdout) if pipe is not None
            ]
            stream = self._process.stdout if monitor else self._process.stdin
            os.set_blocking(stream.fileno(), False)
            return True
        except (OSError, ValueError):
            self._failed = True
            return False  # A partially acquired child remains owned until close.

    def _live(self):
        return (
            self._process is not None
            and not self._stopping
            and not self._failed
            and self._process.poll() is None
        )

    def _fault(self):
        self._failed = True
        raise PulseError('PCM stream unavailable')

    def read(self):
        if self._kind != 'monitor':
            raise ValueError('Not a playback monitor')
        if not self._live():
            self._fault()
        if len(self._buffer) < 480:
            try:
                if not select.select([self._process.stdout], [], [], 0.1)[0]:
                    return None
                chunk = os.read(self._process.stdout.fileno(), 8192)
            except BlockingIOError:
                return None
            except (OSError, ValueError):
                self._fault()
            if not chunk:
                self._fault()
            self._buffer.extend(chunk)
            if len(self._buffer) > 3 * 480:
                skip = (len(self._buffer) - 2 * 480) // 480 * 480
                del self._buffer[:skip]
                self.dropped_blocks += skip // 480
        if len(self._buffer) < 480:
            return None
        block = bytes(self._buffer[:480])
        del self._buffer[:480]
        return block

    def write(self, pcm):
        if self._kind != 'microphone' or len(pcm) != 240:
            raise ValueError('Expected120 microphone PCM samples')
        if not self._live():
            self._fault()
        try:
            # The pipe is nonblocking; never wait while stop/generation is serialized.
            count = os.write(self._process.stdin.fileno(), pcm)
        except BlockingIOError:
            return False
        except (OSError, ValueError):
            self._fault()
        # A partial sample cannot be silently prepended to the next packet.
        if count != len(pcm):
            self._fault()
        return True

    def ready(self):
        if self._kind != 'microphone' or not self._live():
            return False
        try:
            result = subprocess.run(
                ['pactl', '--format=json', 'list', 'sink-inputs'],
                capture_output=True,
                text=True,
                timeout=0.5,
            )
            if result.returncode:
                return False
            rows = json.loads(result.stdout)
            if not isinstance(rows, list):
                return False
            for row in rows:
                properties = row.get('properties') if isinstance(row, dict) else None
                if (
                    isinstance(properties, dict)
                    and properties.get('media.name') == self._name
                    and properties.get('application.process.id') == str(self._process.pid)
                ):
                    return self._live()
        except (OSError, ValueError, subprocess.TimeoutExpired):
            pass
        return False

    def close(self):
        self._stopping = True
        self._buffer.clear()
        if self._process is None:
            return True
        if not self._reaped:
            try:
                if self._process.poll() is None:
                    self._process.terminate()
                try:
                    self._process.wait(timeout=0.5)
                except subprocess.TimeoutExpired:
                    self._process.kill()
                    self._process.wait(timeout=0.5)
                self._reaped = True
            except (OSError, subprocess.TimeoutExpired):
                return False
        for pipe in tuple(self._pipes):
            try:
                pipe.close()
            except OSError:
                continue
            self._pipes.remove(pipe)
        return not self._pipes

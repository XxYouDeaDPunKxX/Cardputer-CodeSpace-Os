"""Opt-in host diagnostic launcher; never installed into firmware or host runtime.

Run with the identified host environment/PYTHONPATH, followed by the normal
service arguments. Create OUTPUT/ARM before connecting. Capture raw rendered
pixels and T/J/F records at the producer boundary, not delayed screenshots.
"""

import argparse
from dataclasses import asdict
import json
import os
from pathlib import Path
import struct
import sys
from time import monotonic_ns


class SequenceProbe:
    def __init__(self, directory, *, frames=64, seconds=15, byte_limit=24*1024*1024,
                 clock=monotonic_ns):
        self.directory = Path(directory)
        self.directory.mkdir(mode=0o700, exist_ok=False)
        self.frames, self.seconds, self.byte_limit = frames, seconds, byte_limit
        self.clock = clock
        self.owner = self.started = None
        self.active = self.closed = False
        self.count = self.used = 0
        self.source = None
        self.records = []

    def begin(self, context, lossless):
        if self.closed or self.owner not in (None, context.session):
            return False
        if not (self.directory/'ARM').is_file():
            return False
        now = self.clock()
        if self.started is None:
            self.started, self.owner = now, context.session
        if now-self.started >= self.seconds*1_000_000_000:
            self.stop('time-limit')
            return False
        self.context, self.lossless = context, lossless
        self.source, self.records = None, []
        self.buffered = 0
        self.active = True
        return True

    def rendered(self, frame):
        if self.active:
            self.source, self.rendered_ns = frame, self.clock()

    def record(self, kind, payload):
        if not self.active or kind not in ('T', 'J', 'F'):
            return
        if self.buffered+len(payload)+5 > self.byte_limit-self.used:
            self.stop('byte-limit')
            return
        self.records.append((kind, payload, self.clock()))
        self.buffered += len(payload)+5

    def end(self, successful):
        if not self.active:
            return
        self.active = False
        try:
            if self.clock()-self.started >= self.seconds*1_000_000_000:
                self.stop('time-limit')
                return
            if not successful:
                self.stop('incomplete-step')
                return
            if not self.records:
                return
            if self.source is None or self.records[-1][0] != 'F':
                self.stop('incomplete-frame')
                return
            raw = self.source.image.tobytes()
            metadata = {
                'version': 1, 'frame': struct.unpack_from('<I', self.records[-1][1])[0],
                'session': self.context.session, 'capabilities': self.context.capabilities,
                'lossless_enabled': self.lossless, 'geometry': asdict(self.source.geometry),
                'size': list(self.source.image.size), 'rgb_bytes': len(raw),
                'rendered_ns': self.rendered_ns,
                'sent_ns': [stamp for _, _, stamp in self.records],
            }
            header = json.dumps(metadata, separators=(',', ':')).encode()
            wire = b''.join(kind.encode()+struct.pack('<I', len(payload))+payload
                            for kind, payload, _ in self.records)
            size = 4+len(header)+len(raw)+len(wire)
            if self.used+size > self.byte_limit:
                self.stop('byte-limit')
                return
            path = self.directory/f'{self.count:04d}.frame'
            temporary = path.with_suffix('.partial')
            with os.fdopen(os.open(temporary, os.O_WRONLY|os.O_CREAT|os.O_EXCL, 0o600), 'wb') as stream:
                stream.write(struct.pack('<I', len(header)))
                stream.write(header)
                stream.write(raw)
                stream.write(wire)
            os.rename(temporary, path)
            self.used += size
            self.count += 1
            if self.count >= self.frames:
                self.stop('frame-limit')
        except (OSError, ValueError, TypeError, struct.error) as error:
            self.stop('capture-error-'+type(error).__name__)
        finally:
            self.source, self.records = None, []

    def stop(self, reason):
        self.active, self.closed = False, True
        self.source, self.records = None, []
        try:
            report = {'reason': reason, 'frames': self.count, 'frame_bytes': self.used,
                      'session': self.owner, 'timing_benchmark': False}
            with os.fdopen(os.open(self.directory/'result.json',
                                  os.O_WRONLY|os.O_CREAT|os.O_TRUNC, 0o600), 'w') as stream:
                json.dump(report, stream)
        except OSError:
            pass  # A failed diagnostic must not fail the desktop session.


class ObservedView:
    def __init__(self, view, probe):
        self.view, self.probe = view, probe

    def __getattr__(self, name):
        return getattr(self.view, name)

    def render(self, *args, **kwargs):
        frame = self.view.render(*args, **kwargs)
        self.probe.rendered(frame)
        return frame


def observed_producer(original, probe):
    class ObservedProducer(original):
        def step(self, *args, **kwargs):
            try:
                observing = probe.begin(self._context, self._lossless.enabled)
            except OSError:
                probe.stop('arm-error')
                observing = False
            if not observing:
                return super().step(*args, **kwargs)
            view, self._view = self._view, ObservedView(self._view, probe)
            successful = False
            try:
                result = super().step(*args, **kwargs)
                # False means an ordinary idle iteration, not an aborted send.
                successful = result is not None
                return result
            finally:
                self._view = view
                probe.end(successful)

        def _record(self, kind, payload):
            result = super()._record(kind, payload)
            if probe.owner == self._context.session:
                probe.record(kind, payload)
            return result

    return ObservedProducer


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--output', required=True, type=Path)
    parser.add_argument('service_args', nargs=argparse.REMAINDER)
    args = parser.parse_args(argv)
    if not args.output.is_absolute():
        parser.error('--output must be an absolute private directory')
    from csos_host import desktop_runtime
    from csos_host.__main__ import main as service
    original, arguments = desktop_runtime.VideoProducer, sys.argv
    service_args = args.service_args[1:] if args.service_args[:1] == ['--'] else args.service_args
    sys.argv = ['csos_host', *service_args]
    probe = None
    try:
        try:
            probe = SequenceProbe(args.output)
        except OSError:
            print('Diagnostic directory unavailable; running the ordinary desktop service.',
                  file=sys.stderr)
            return service()
        desktop_runtime.VideoProducer = observed_producer(original, probe)
        return service()
    finally:
        desktop_runtime.VideoProducer, sys.argv = original, arguments
        if probe is not None and not probe.closed:
            probe.stop('service-exit')


if __name__ == '__main__':
    raise SystemExit(main())

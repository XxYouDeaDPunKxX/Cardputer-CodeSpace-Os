"""Source0592cf7 authenticated-P lease; no renewal timer or activity RPC here."""
import json
import math
import os
from pathlib import Path
import secrets
import tempfile
from threading import Lock
import time

_file_lock = Lock()


def _process_start():
    try:
        return Path('/proc/self/stat').read_text().rsplit(')', 1)[1].split()[19]
    except (OSError, IndexError):
        return None


class Lease:
    def __init__(self, path, *, clock=time.time):
        self._path = Path(path)
        if not self._path.is_absolute():
            raise ValueError('The presence lease path must be absolute')
        self._clock = clock
        self._owner = secrets.token_hex(16)
        self._start = _process_start()
        self._closed = False

    def __call__(self):
        with _file_lock:
            now = self._clock()
            if self._closed or not math.isfinite(now) or now < 0 or self._start is None:
                return False
            record = {'at': now, 'pid': os.getpid(), 'owner': self._owner, 'source_start': self._start}
            temporary = None
            try:
                fd, name = tempfile.mkstemp(prefix='.presence-', dir=self._path.parent)
                temporary = Path(name)
                with os.fdopen(fd, 'w', encoding='utf-8') as stream:
                    json.dump(record, stream, separators=(',', ':'))
                os.replace(temporary, self._path)
                return True
            except OSError:
                return False  # The independent consumer expires old presence.
            finally:
                if temporary is not None:
                    try:
                        temporary.unlink(missing_ok=True)
                    except OSError:
                        pass

    def close(self):
        with _file_lock:
            self._closed = True
            try:
                with self._path.open(encoding='utf-8') as stream:
                    record = json.loads(stream.read(4097))
                if isinstance(record, dict) and record.get('owner') == self._owner and record.get('pid') == os.getpid():
                    self._path.unlink(missing_ok=True)
            except (OSError, ValueError):
                pass

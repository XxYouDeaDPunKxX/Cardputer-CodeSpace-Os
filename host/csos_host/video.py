"""Source JPEG/motion/refinement composed with paired frame ownership.

Source0592cf7 Session.run/csos_quality, derived from CXL0484fabb. No socket
or producer thread is created here. The runtime supplies the owned send call.
"""

from threading import RLock
from time import monotonic
import struct
from . import protocol
from .images import COLUMNS, ROWS, dirty_tiles, regions_for_tiles, covered_tiles, encode_jpeg
from .lossless import LosslessRepair
from .packed_image import plan_packed
from .regional import RegionalPlanner, RegionalRecord

QUALITY = ((45, 2), (70, 0), (88, 0))


class CaptureUnavailable(RuntimeError):
    """No image was sent; the source runtime retries acquisition after500ms."""


class VideoProducer:
    def __init__(
        self,
        context,
        view,
        frames,
        capture,
        input,
        send,
        lock=None,
        clock=None,
        *,
        regional=False,
        adaptive=False,
        audio_active=None,
        media_telemetry=False,
        recenter=None,
    ):
        protocol.record_header(ord('H'), 0, 'host', context)
        if context.capabilities & ~protocol.RUNTIME_DESKTOP_CAPABILITIES:
            raise ValueError('Unsupported desktop capabilities')
        if context.capabilities & protocol.CAP_DUPLEX and not callable(audio_active):
            raise ValueError('A negotiated audio owner is required')
        if type(regional) is not bool or type(adaptive) is not bool:
            raise ValueError('Invalid source video options')
        self._context, self._view, self._frames = context, view, frames
        self._capture, self._input, self._send = capture, input, send
        self._recenter = recenter
        self._lock = RLock() if lock is None else lock
        self._clock = monotonic if clock is None else clock
        self._quality = 1
        self._previous = self._revision = None
        self._low_quality = set()
        self._last_send = self._last_change = self._clock()
        self._last_motion = 0.0
        self._lossless = LosslessRepair()
        self._activity_at = 0.0
        self._generation = 0
        self._regional = RegionalPlanner(self._lock, adaptive) if regional else None
        self._audio_active = audio_active
        self._media = {} if media_telemetry else None

    def take_media(self):
        with self._lock:
            if self._media is None:
                return None
            row = self._media
            self._media = {}
            return {
                **dict.fromkeys(
                    (
                        'capture_us',
                        'encode_us',
                        'credit_us',
                        'send_us',
                        'records',
                        'frames',
                        'jpeg_bytes',
                        'packed_images',
                        'packed_bytes',
                        'quality_mask',
                        'subsampling_mask',
                    ),
                    0,
                ),
                'jpeg_q_min': -1,
                'jpeg_q_max': -1,
                **row,
            }

    def _media_add(self, **counts):
        with self._lock:
            for key, value in counts.items():
                self._media[key] = self._media.get(key, 0) + value

    @property
    def quality(self):
        with self._lock:
            return self._quality

    @property
    def region_metrics(self):
        with self._lock:
            if self._regional is None:
                return None
            result = self._regional.snapshot()
            result['low_quality_cells'] = len(self._low_quality)
            return result

    def acknowledged(self):
        if self._regional:
            self._regional.complete_through(
                min(self._frames.acknowledged_frame, self._frames.committed_frame)
            )

    def activate_lossless(self, version):
        if not self._context.capabilities & protocol.CAP_LOSSLESS:
            raise ValueError('Lossless was not negotiated')
        with self._lock:
            was_enabled = self._lossless.enabled
            accepted = self._lossless.enable(version)
            if accepted and not was_enabled:
                self._view.refresh()
            return accepted

    def note_input(self):
        with self._lock:
            self._generation += 1
            self._activity_at = self._clock()

    def set_quality(self, index):
        if type(index) is not int or not 0 <= index < len(QUALITY):
            raise ValueError('Invalid quality index')
        with self._lock:
            self._quality = index
            self._view.refresh()

    def step(self, *, repair_interval=0.04):
        # Never wait for frame credit while holding the session/render lock:
        # the reader must remain able to accept ACK, input and cancellation.
        started = self._clock() if self._media is not None else 0
        ticket = self._frames.begin()
        if self._media is not None:
            self._media_add(credit_us=round((self._clock() - started) * 1000000))
        if ticket is None:
            return None
        try:
            with self._lock:
                quality = self._quality
                generation = self._generation
                activity_at = self._activity_at
                try:
                    started = self._clock() if self._media is not None else 0
                    frame = self._view.render(
                        self._capture,
                        self._capture.monitors(),
                        self._input,
                        recenter=self._recenter,
                    )
                    cursor_position = self._input.cursor_pos() if self._regional else None
                    if self._media is not None:
                        self._media_add(capture_us=round((self._clock() - started) * 1000000))
                except Exception as error:
                    self._frames.discard(ticket)
                    raise CaptureUnavailable('Desktop acquisition is unavailable') from error
            now = self._clock()
            raw = frame.image.tobytes()
            full = self._previous is None or frame.revision != self._revision
            dirty = dirty_tiles(None if full else self._previous, raw)
            target = QUALITY[quality]
            pending = set() if full else set(self._low_quality)
            changed_at, motion_at = self._last_change, self._last_motion
            started = self._clock() if self._media is not None else 0
            records, changed_at, motion_at = self._jpeg_records(
                frame, dirty, pending, target, now, full, cursor_position
            )
            if (not full and self._context.capabilities & protocol.CAP_PACKED_LOSSLESS
                    and self._lossless.enabled and 1 <= len(records) <= 2
                    and all(record.cause=='content' and record.part.box!=(0,0,320,240)
                            for record in records)):
                packed=plan_packed(frame.image,[record.part.box for record in records])
                if packed is not None:
                    records=[RegionalRecord('content',part,True) for part in packed]
            if self._media is not None:
                self._record_jpeg_metrics(records, started)
            if not records:
                repair = self._lossless.batch(
                    frame.image,
                    frame.revision,
                    raw,
                    now,
                    activity_at,
                    self._frames.fully_acknowledged,
                    bool(pending),
                )
                if repair:
                    with self._lock:
                        current = generation == self._generation and self._frames.fully_acknowledged
                    if not current:
                        self._frames.discard(ticket)
                        return False
                    if self._regional:
                        self._regional.plan_lossless()
                    for part in repair:
                        left, top, right, bottom = part.box
                        self._record(
                            'J',
                            struct.pack(
                                '<HHHHI', left, top, right - left, bottom - top, len(part.payload)
                            )
                            + part.payload,
                        )
                        if self._regional:
                            self._regional.record_sent('lossless', part, self._clock())
                    self._finish_frame(ticket, frame, quality, {'lossless'})
                    self._last_send = self._clock()
                    self._lossless.commit(len(repair), self._last_send, repair_interval)
                    return True
                if now - self._last_send > 2:
                    self._record('H', b'')
                    self._last_send = self._clock()
                self._frames.discard(ticket)
                return False
            painted_boxes = []
            wire_bytes = 0
            for record in records:
                part = record.part
                left, top, right, bottom = part.box
                payload = (
                    struct.pack('<HHHHI', left, top, right - left, bottom - top, len(part.payload))
                    + part.payload
                )
                with self._lock:
                    repair_enabled = self._lossless.enabled
                self._record('b' if record.packed else 'T', payload)
                if record.packed and self._media is not None:
                    self._media_add(packed_images=1,packed_bytes=len(payload)+8)
                if self._regional:
                    self._regional.record_sent(record.cause, part, self._clock())
                if repair_enabled and not record.packed:
                    painted_boxes.append(part.box)
                    wire_bytes += 8 + len(payload)
                painted = covered_tiles((part.box,))
                if record.packed or (part.quality, part.subsampling) == target:
                    pending -= painted
                else:
                    pending |= painted
            self._finish_frame(ticket, frame, quality, {record.cause for record in records})
            # Only a complete successful F write commits the comparison/repair
            # state. A partial tile or frame send invalidates the entire flow.
            self._previous, self._revision = raw, frame.revision
            self._low_quality = pending
            self._last_change, self._last_motion, self._last_send = (
                changed_at,
                motion_at,
                self._clock(),
            )
            with self._lock:
                if records[0].packed:
                    self._lossless.exact_sent(frame.revision,raw,
                        [record.part.box for record in records],self._last_send)
                else:
                    self._lossless.jpeg_sent(
                        frame.revision, raw, painted_boxes, wire_bytes, self._last_send
                    )
            return True
        except CaptureUnavailable:
            raise
        except Exception:
            self._frames.abort(ticket)
            raise

    def _record_jpeg_metrics(self, records, started):
        self._media_add(encode_us=round((self._clock() - started) * 1000000))
        with self._lock:
            for record in records:
                if record.packed:continue
                part = record.part
                self._media['jpeg_bytes'] = self._media.get('jpeg_bytes', 0) + len(part.payload)
                self._media['jpeg_q_min'] = min(self._media.get('jpeg_q_min', 100), part.quality)
                self._media['jpeg_q_max'] = max(self._media.get('jpeg_q_max', 0), part.quality)
                self._media['subsampling_mask'] = self._media.get('subsampling_mask', 0) | (
                    1 << part.subsampling
                )

    def _jpeg_records(self, frame, dirty, pending, target, now, full, cursor_position):
        changed_at, motion_at = self._last_change, self._last_motion
        if self._regional:
            return (
                self._regional.plan(frame, dirty, pending, target, now, full, cursor_position),
                changed_at,
                motion_at,
            )
        if dirty:
            motion = not full and (
                len(dirty) > COLUMNS * ROWS * 0.3
                or (now - motion_at < 0.5 and len(dirty) > COLUMNS * ROWS * 0.08)
            )
            settings = (max(25, target[0] - 30), 2) if motion else target
            if motion:
                motion_at = now
            changed_at = now
            boxes = regions_for_tiles(dirty)
        elif pending and now - changed_at > 0.25:
            settings = target
            boxes = regions_for_tiles(pending)
        else:
            return [], changed_at, motion_at
        cause = 'content' if dirty else 'jpeg_refine'
        return (
            [
                RegionalRecord(cause, p)
                for box in boxes
                for p in encode_jpeg(frame.image, box, *settings)
            ],
            changed_at,
            motion_at,
        )

    def _finish_frame(self, ticket, frame, quality, causes):
        flags = (
            (protocol.FRAME_STRETCHED if frame.stretch else 0)
            | (0 if frame.cursor_visible else protocol.FRAME_CURSOR_HIDDEN)
            | protocol.frame_capability_flags(self._context.capabilities)
        )
        if (
            self._context.capabilities & protocol.CAP_DUPLEX
            and self._audio_active
            and self._audio_active()
        ):
            flags |= protocol.FRAME_PLAYBACK_ACTIVE
        metadata = struct.pack(
            '<IHBBBBB',
            ticket.frame,
            frame.ratio_x100,
            frame.geometry.zoom_index,
            frame.zoom_count,
            quality,
            frame.monitor_number,
            flags,
        )
        self._frames.announce(ticket, frame.geometry)
        self._record('F', metadata)
        self._frames.commit(ticket)
        if self._media is not None:
            self._media_add(frames=1)
            with self._lock:
                self._media['quality_mask'] = self._media.get('quality_mask', 0) | (1 << quality)
        if self._regional:
            with self._lock:
                self.acknowledged()
                self._regional.frame_sent(ticket.frame, causes)
                self.acknowledged()

    def _record(self, kind, payload):
        header = protocol.record_header(ord(kind), len(payload), 'host', self._context)
        protocol.validate_record(
            protocol.parse_record_header(header, 'host', self._context),
            payload,
            'host',
            self._context,
        )
        started = self._clock() if self._media is not None else 0
        self._send(header + payload)
        if self._media is not None:
            self._media_add(send_us=round((self._clock() - started) * 1000000), records=1)

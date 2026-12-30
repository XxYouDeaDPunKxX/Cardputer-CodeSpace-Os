"""Source regional JPEG planning; no socket, capture or frame-credit ownership.

Source0592cf7 csos_quality.py. Actual paired T wire overhead is20 bytes.
"""

from dataclasses import dataclass
from .images import COLUMNS, ROWS, WIDTH, HEIGHT, TILE_WIDTH, TILE_HEIGHT
from .images import EncodedRegion, regions_for_tiles, covered_tiles, encode_jpeg
from .view import CURSOR_SHAPE


def choose_region_encoding(image, tiles, quality, subsampling, limit):
    coarse = regions_for_tiles(tiles)
    active = {}
    exact = []
    for row in range(ROWS + 1):
        runs = []
        for col in sorted(x for x, y in tiles if y == row):
            if runs and runs[-1][1] == col:
                runs[-1] = (runs[-1][0], col + 1)
            else:
                runs.append((col, col + 1))
        spans = set(runs)
        for span in list(active):
            if span not in spans:
                exact.append(
                    (
                        span[0] * TILE_WIDTH,
                        active.pop(span) * TILE_HEIGHT,
                        span[1] * TILE_WIDTH,
                        row * TILE_HEIGHT,
                    )
                )
        for span in spans:
            active.setdefault(span, row)
    exact.sort()

    def encode(boxes):
        return [
            part for box in boxes for part in encode_jpeg(image, box, quality, subsampling, limit)
        ]

    old = encode(coarse)
    area = lambda boxes: sum((r - l) * (b - t) for l, t, r, b in boxes)
    if exact == coarse or area(exact) >= area(coarse):
        return coarse, old
    new = encode(exact)

    def cost(parts):
        return sum(20 + len(p.payload) for p in parts), area([p.box for p in parts]), len(parts)

    old_cost, new_cost = cost(old), cost(new)
    if all(a <= b for a, b in zip(new_cost, old_cost)) and new_cost != old_cost:
        return exact, new
    return coarse, old


@dataclass(frozen=True)
class RegionalRecord:
    cause: str
    part: EncodedRegion
    packed: bool = False


class RegionalPlanner:
    def __init__(self, shared_state_lock, adaptive=False):
        self._lock = shared_state_lock
        self._adaptive = adaptive
        self._revision = None
        self._last_change = {}
        self._motion_at = {}
        self._cursor = set()
        self._counts = {
            phase: dict.fromkeys(('content', 'jpeg_refine', 'lossless'), 0)
            for phase in ('planned', 'sent', 'completed')
        }
        self._bytes = dict.fromkeys(('content', 'jpeg_refine', 'lossless'), 0)
        self._batches = {'sent': 0, 'completed': 0}
        self._pending = {}
        self._last_sent = 0
        self._choices = 0

    @staticmethod
    def _cursor_tiles(frame, position):
        if not frame.cursor_visible:
            return set()
        dx, dy, dw, dh = frame.geometry.destination
        l, t, r, b = frame.geometry.capture
        cx, cy = position
        x, y = round(dx + (cx - l) * dw / (r - l)), round(dy + (cy - t) * dh / (b - t))
        if not 0 <= x < WIDTH or not 0 <= y < HEIGHT:
            return set()
        right = x + max(p[0] for p in CURSOR_SHAPE) + 1
        bottom = y + max(p[1] for p in CURSOR_SHAPE) + 1
        return {
            (col, row)
            for row in range(y // TILE_HEIGHT, min(ROWS, (bottom + TILE_HEIGHT - 1) // TILE_HEIGHT))
            for col in range(x // TILE_WIDTH, min(COLUMNS, (right + TILE_WIDTH - 1) // TILE_WIDTH))
        }

    def _encode(self, image, tiles, quality, subsampling):
        boxes = regions_for_tiles(tiles)
        if self._adaptive:
            selected, parts = choose_region_encoding(image, tiles, quality, subsampling, 8192)
            if selected != boxes:
                with self._lock:
                    self._choices += 1
            return selected, parts
        return boxes, [p for box in boxes for p in encode_jpeg(image, box, quality, subsampling)]

    def plan(self, frame, dirty, low_quality, target, now, full, cursor_position):
        regions_for_tiles(dirty)
        regions_for_tiles(low_quality)  # Validate bounded grid before metadata changes.
        cursor = self._cursor_tiles(frame, cursor_position)
        with self._lock:
            if frame.revision != self._revision:
                self._revision = frame.revision
                self._last_change.clear()
                self._motion_at.clear()
                self._cursor = set()
            actual = dirty - cursor - self._cursor
            recent = {
                tile
                for tile in actual
                if tile in self._motion_at and now - self._motion_at[tile] <= 0.5
            }
            for tile in dirty:
                self._last_change[tile] = now
            if not full:
                for tile in actual:
                    self._motion_at[tile] = now
            self._cursor = cursor
        q, sub = target
        plans = []
        if full:
            plans.append(('content', encode_jpeg(frame.image, (0, 0, WIDTH, HEIGHT), q, sub)))
        else:
            motion = actual if len(actual) > COLUMNS * ROWS * 0.3 else recent
            still = dirty - motion
            motion_boxes = []
            if motion:
                motion_boxes, parts = self._encode(frame.image, motion, max(25, q - 30), 2)
                plans.append(('content', parts))
            if still:
                plans.append(('content', self._encode(frame.image, still, q, sub)[1]))
            area = sum((r - l) * (b - t) for l, t, r, b in motion_boxes)
            eligible = (
                sorted(
                    (
                        cell
                        for cell in low_quality - dirty
                        if now - self._last_change.get(cell, now) >= 0.25
                    ),
                    key=lambda cell: (self._last_change.get(cell, now), cell[1], cell[0]),
                )
                if area <= WIDTH * HEIGHT * 0.3
                else []
            )
            boxes = []
            for x, y in sorted(eligible[:COLUMNS], key=lambda cell: (cell[1], cell[0])):
                if boxes and boxes[-1][1] == y * TILE_HEIGHT and boxes[-1][2] == x * TILE_WIDTH:
                    l, t, _, b = boxes[-1]
                    boxes[-1] = (l, t, (x + 1) * TILE_WIDTH, b)
                else:
                    boxes.append(
                        (
                            x * TILE_WIDTH,
                            y * TILE_HEIGHT,
                            (x + 1) * TILE_WIDTH,
                            (y + 1) * TILE_HEIGHT,
                        )
                    )
            if boxes:
                plans.append(
                    (
                        'jpeg_refine',
                        [p for box in boxes for p in encode_jpeg(frame.image, box, q, sub, 4076)],
                    )
                )
        with self._lock:
            for cause in {cause for cause, _ in plans}:
                self._counts['planned'][cause] += 1
        records = []
        refine_bytes = 0
        for cause, parts in plans:
            for part in parts:
                size = 20 + len(part.payload)
                if cause == 'jpeg_refine':
                    if refine_bytes + size > 4096:
                        continue
                    refine_bytes += size
                records.append(RegionalRecord(cause, part))
        return records

    def record_sent(self, cause, part, now):
        with self._lock:
            if cause != 'lossless':
                for cell in covered_tiles((part.box,)):
                    self._last_change.setdefault(cell, now)
            self._bytes[cause] += 20 + len(part.payload)

    def plan_lossless(self):
        with self._lock:
            self._counts['planned']['lossless'] += 1

    def frame_sent(self, frame, causes):
        with self._lock:
            if not 0 < frame <= 0xFFFFFFFF or frame <= self._last_sent or len(self._pending) >= 2:
                raise ValueError('Invalid regional frame progress')
            self._last_sent = frame
            self._pending[frame] = frozenset(causes)
            self._batches['sent'] += 1
            for cause in causes:
                self._counts['sent'][cause] += 1

    def complete_through(self, acknowledged):
        # Caller supplies only FrameFlow's accepted cumulative ACK, never peer data.
        with self._lock:
            for frame in list(self._pending):
                if frame <= acknowledged:
                    for cause in self._pending.pop(frame):
                        self._counts['completed'][cause] += 1
                    self._batches['completed'] += 1

    def snapshot(self):
        with self._lock:
            return {
                'counts': {phase: dict(counts) for phase, counts in self._counts.items()},
                'bytes': dict(self._bytes),
                'batches': dict(self._batches),
                'geometry_choices': self._choices,
                'pending_frames': tuple(self._pending),
            }

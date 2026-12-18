"""Bounded panel encoding; no socket or frame progress.

Source algorithms: CS OS0592cf7 server/cxl_remote_server.py, derived from
cardputer-xl-remote0484fabb. Provenance: THIRD_PARTY.md.
"""
from dataclasses import dataclass
import io
from PIL import Image
from .protocol import DESKTOP_IMAGE_LIMIT

WIDTH, HEIGHT, TILE_WIDTH, TILE_HEIGHT = 320, 240, 32, 16
COLUMNS, ROWS = WIDTH//TILE_WIDTH, HEIGHT//TILE_HEIGHT


class ImageEncodingError(RuntimeError):
    pass


@dataclass(frozen=True)
class EncodedRegion:
    box: tuple
    payload: bytes
    quality: int
    subsampling: int


def dirty_tiles(previous, current):
    expected = WIDTH*HEIGHT*3
    if not isinstance(current,bytes) or len(current)!=expected or (previous is not None
            and (not isinstance(previous,bytes) or len(previous)!=expected)):
        raise ValueError("Expected exact RGB320x240 buffers")
    if previous is None:
        return {(x,y) for y in range(ROWS) for x in range(COLUMNS)}
    changed = set(); row = WIDTH*3
    for band in range(ROWS):
        start = band*TILE_HEIGHT*row; end = start+TILE_HEIGHT*row
        if previous[start:end]==current[start:end]:
            continue
        for column in range(COLUMNS):
            for y in range(TILE_HEIGHT):
                offset = start+y*row+column*TILE_WIDTH*3
                if previous[offset:offset+TILE_WIDTH*3]!=current[offset:offset+TILE_WIDTH*3]:
                    changed.add((column,band)); break
    return changed


def regions_for_tiles(tiles):
    if not isinstance(tiles,(set,frozenset)) or len(tiles)>COLUMNS*ROWS:
        raise ValueError("Expected a bounded panel tile set")
    spans = {}
    for cell in tiles:
        if (not isinstance(cell,tuple) or len(cell)!=2 or any(type(value) is not int for value in cell)
                or not 0<=cell[0]<COLUMNS or not 0<=cell[1]<ROWS):
            raise ValueError("Invalid panel tile")
        column,band = cell
        left,right = spans.get(band,(column,column))
        spans[band] = min(left,column),max(right,column)
    regions = []; run = None
    for band in range(ROWS+1):
        span = spans.get(band)
        if span is None:
            if run is not None:
                regions.append((run[0]*TILE_WIDTH,run[2]*TILE_HEIGHT,(run[1]+1)*TILE_WIDTH,band*TILE_HEIGHT))
            run = None
        elif run is None:
            run = [span[0],span[1],band]
        else:
            run[0],run[1] = min(run[0],span[0]),max(run[1],span[1])
    return regions


def _box(box):
    if not isinstance(box,(tuple,list)) or len(box)!=4 or any(type(value) is not int for value in box):
        raise ValueError("Invalid panel region")
    left,top,right,bottom = box
    if (not 0<=left<right<=WIDTH or not 0<=top<bottom<=HEIGHT
            or left%TILE_WIDTH or right%TILE_WIDTH or top%TILE_HEIGHT or bottom%TILE_HEIGHT):
        raise ValueError("Expected a bounded grid-aligned panel region")
    return tuple(box)


def covered_tiles(boxes):
    painted = set()
    for box in boxes:
        left,top,right,bottom = _box(box)
        painted.update((x,y) for y in range(top//TILE_HEIGHT,bottom//TILE_HEIGHT)
                       for x in range(left//TILE_WIDTH,right//TILE_WIDTH))
    return painted


def encode_jpeg(image, box, quality, subsampling, limit=DESKTOP_IMAGE_LIMIT):
    box = _box(box)
    if not isinstance(image,Image.Image) or image.mode!="RGB" or image.size!=(WIDTH,HEIGHT):
        raise ValueError("Expected an RGB320x240 panel image")
    if (type(quality) is not int or not 0<=quality<=100 or type(subsampling) is not int or not 0<=subsampling<=2
            or type(limit) is not int or not 1<=limit<=DESKTOP_IMAGE_LIMIT):
        raise ValueError("Invalid JPEG settings or negotiated image limit")
    return _encode(image,box,quality,subsampling,limit)


def _encode(image, box, quality, subsampling, limit):
    output = io.BytesIO()
    image.crop(box).save(output,"JPEG",quality=quality,subsampling=subsampling,optimize=False,progressive=False)
    payload = output.getvalue()
    if len(payload)<=limit:
        return [EncodedRegion(box,payload,quality,subsampling)]
    left,top,right,bottom = box
    if bottom-top>TILE_HEIGHT:
        middle = top+((bottom-top)//TILE_HEIGHT//2)*TILE_HEIGHT
        return (_encode(image,(left,top,right,middle),quality,subsampling,limit)
                +_encode(image,(left,middle,right,bottom),quality,subsampling,limit))
    if right-left>TILE_WIDTH:
        middle = left+((right-left)//TILE_WIDTH//2)*TILE_WIDTH
        return (_encode(image,(left,top,middle,bottom),quality,subsampling,limit)
                +_encode(image,(middle,top,right,bottom),quality,subsampling,limit))
    if quality>10:
        return _encode(image,box,max(10,quality-20),2,limit)
    raise ImageEncodingError("JPEG cell exceeds the negotiated image limit")

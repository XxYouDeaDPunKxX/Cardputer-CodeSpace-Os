"""Executing Linux view behavior and immutable image geometry.

Source0592cf7 render and executed csos_touch extension, derived from CXL0484fabb.
Resource/controller ownership remains with the caller; render is not frame ACK.
"""
from dataclasses import dataclass
from PIL import Image, ImageDraw
from .images import WIDTH, HEIGHT

ZOOM_RATIOS = (4.0,3.0,2.0,1.5,1.0)
CURSOR_SHAPE = ((0,0),(0,15),(4,11),(7,17),(9,16),(6,10),(11,10))


@dataclass(frozen=True)
class Monitor:
    left: int
    top: int
    width: int
    height: int

    def __post_init__(self):
        if (any(type(value) is not int for value in (self.left,self.top,self.width,self.height))
                or not 1<=self.width<=65535 or not 1<=self.height<=65535):
            raise ValueError("Invalid monitor geometry")


@dataclass(frozen=True)
class ViewGeometry:
    monitor: Monitor
    monitor_index: int
    zoom_index: int
    ratio_x: float
    ratio_y: float
    origin: tuple
    capture: tuple
    destination: tuple

    def touch(self, x, y):
        dx,dy,width,height = self.destination
        if (type(x) is not int or type(y) is not int or not 0<=x<WIDTH or not 0<=y<HEIGHT
                or not dx<=x<dx+width or not dy<=y<dy+height or width<=0 or height<=0):
            return None
        left,top,right,bottom = self.capture
        return left+(x-dx)*(right-left)//width,top+(y-dy)*(bottom-top)//height


@dataclass(frozen=True)
class RenderedView:
    image: object
    geometry: ViewGeometry
    zoom_count: int
    stretch: bool
    cursor_visible: bool
    revision: int

    @property
    def monitor_number(self):
        return self.geometry.monitor_index+1

    @property
    def ratio_x100(self):
        return max(1,min(65535,round(max(self.geometry.ratio_x,self.geometry.ratio_y)*100)))


class DesktopView:
    # One session owner serializes render/commands, as the executing reference.
    def __init__(self, stretch, cursor=True):
        if type(stretch) is not bool or type(cursor) is not bool:
            raise ValueError("Invalid view configuration")
        self._stretch,self._cursor = stretch,cursor
        self._zoom_index = self._monitor_index = 0
        self._origin = self._geometry = None
        self._cache_key = self._cache_raw = self._cache_image = None
        self._recenter = False
        self._revision = 1

    @property
    def geometry(self):
        return self._geometry

    def render(self, capture, monitors, input, *, recenter=None):
        if not monitors or len(monitors)>255 or any(not isinstance(monitor,Monitor) for monitor in monitors):
            raise ValueError("Expected bounded physical monitor descriptors")
        self._monitor_index %= len(monitors)
        monitor = monitors[self._monitor_index]
        left,top,width,height = monitor.left,monitor.top,monitor.width,monitor.height
        if self._recenter:
            if recenter is not None:recenter(left+width//2,top+height//2)
            self._recenter = False
        cx,cy = input.cursor_pos()
        fit = max(width/WIDTH,height/HEIGHT)
        ratios = (fit,)+tuple(ratio for ratio in ZOOM_RATIOS if ratio<fit-1e-6)
        self._zoom_index = min(self._zoom_index,len(ratios)-1)
        stretch = self._stretch and self._zoom_index==0
        if self._geometry is not None and self._geometry.monitor!=monitor:
            self._origin = None
        if stretch:
            rx,ry = width/WIDTH,height/HEIGHT
            vx,vy,vw,vh = left,top,width,height
        else:
            rx = ry = ratios[self._zoom_index]
            vw,vh = round(WIDTH*rx),round(HEIGHT*ry)
            if self._zoom_index==0:
                vx,vy = left+(width-vw)//2,top+(height-vh)//2
            else:
                origin = self._origin if self._origin is not None else (cx-vw//2,cy-vh//2)
                vx,vy = self._clamp(monitor,rx,ry,origin)
                self._origin = vx,vy
        box = max(vx,left),max(vy,top),min(vx+vw,left+width),min(vy+vh,top+height)
        ix0,iy0,ix1,iy1 = box
        dw,dh = max(1,round((ix1-ix0)/rx)),max(1,round((iy1-iy0)/ry))
        dx,dy = round((ix0-vx)/rx),round((iy0-vy)/ry)
        geometry = ViewGeometry(monitor,self._monitor_index,self._zoom_index,rx,ry,(vx,vy),box,(dx,dy,dw,dh))
        if self._geometry is not None and geometry!=self._geometry:
            self._revision += 1
        canvas = Image.new("RGB",(WIDTH,HEIGHT))
        if ix1>ix0 and iy1>iy0:
            shot = capture.grab(dict(left=ix0,top=iy0,width=ix1-ix0,height=iy1-iy0))
            raw = shot.bgra; key = box,rx,ry
            if tuple(shot.size)!=(ix1-ix0,iy1-iy0) or len(raw)!=(ix1-ix0)*(iy1-iy0)*4:
                raise ValueError("Capture geometry does not match its pixels")
            if key!=self._cache_key or raw!=self._cache_raw:
                image = Image.frombytes("RGB",shot.size,raw,"raw","BGRX")
                if image.size!=(dw,dh):
                    image = image.resize((dw,dh),Image.Resampling.LANCZOS,reducing_gap=2.0)
                self._cache_key,self._cache_raw,self._cache_image = key,raw,image
            canvas.paste(self._cache_image,(dx,dy))
        if self._cursor:
            px,py = (cx-vx)/rx,(cy-vy)/ry
            draw = ImageDraw.Draw(canvas)
            x,y = round(px),round(py)
            if ((not self._zoom_index and -12<x<WIDTH and -18<y<HEIGHT)
                    or (self._zoom_index and 0<=px<WIDTH and 0<=py<HEIGHT)):
                draw.polygon([(x+sx,y+sy) for sx,sy in CURSOR_SHAPE],fill=(255,255,255),outline=(0,0,0))
            elif self._zoom_index:
                x,y = min(max(round(px),4),WIDTH-5),min(max(round(py),4),HEIGHT-5)
                draw.ellipse((x-3,y-3,x+3,y+3),fill=(255,220,0),outline=(0,0,0))
        self._geometry = geometry
        return RenderedView(canvas,geometry,len(ratios),stretch,self._cursor,self._revision)

    def zoom(self, delta):
        if type(delta) is not int or not -128<=delta<=127:
            raise ValueError("Invalid zoom step")
        if delta==0 and self._zoom_index==0:
            self._stretch = not self._stretch
        else:
            self._zoom_index = 0 if delta==0 else max(0,self._zoom_index+delta)
        self._origin = None; self.refresh()

    def next_monitor(self):
        self._monitor_index += 1; self._origin = None; self._recenter = True; self.refresh()

    def refresh(self):
        self._revision += 1

    def set_cursor_visible(self, visible):
        if type(visible) is not bool:
            raise ValueError("Invalid cursor visibility")
        self._cursor = visible; self.refresh()

    def pan(self, displayed_geometry, dx, dy, *, dragging):
        frame,current = displayed_geometry,self._geometry
        if (dragging or not isinstance(frame,ViewGeometry) or current is None or self._origin is None
                or not self._zoom_index or frame.zoom_index!=self._zoom_index or frame.monitor_index!=self._monitor_index
                or frame.monitor!=current.monitor or (frame.ratio_x,frame.ratio_y)!=(current.ratio_x,current.ratio_y)
                or type(dx) is not int or type(dy) is not int or abs(dx)>32 or abs(dy)>32):
            return False
        x,y = self._origin
        origin = self._clamp(current.monitor,current.ratio_x,current.ratio_y,
                             (x+round(dx*frame.ratio_x),y+round(dy*frame.ratio_y)))
        if origin==self._origin:
            return False
        self._origin = origin; self.refresh(); return True

    def follow_pointer(self, previous, current, dx, dy):
        if self._geometry is None or not self._zoom_index or self._origin is None:
            return
        geometry = self._geometry; vx,vy = self._origin
        width,height = round(WIDTH*geometry.ratio_x),round(HEIGHT*geometry.ratio_y)
        if not (vx<=previous[0]<vx+width and vy<=previous[1]<vy+height):
            return
        cx,cy = current
        if dx<0 and cx<vx: vx = cx
        elif dx>0 and cx>=vx+width: vx = cx-width+1
        if dy<0 and cy<vy: vy = cy
        elif dy>0 and cy>=vy+height: vy = cy-height+1
        origin = self._clamp(geometry.monitor,geometry.ratio_x,geometry.ratio_y,(vx,vy))
        if origin!=self._origin:
            self._origin = origin; self.refresh()

    @staticmethod
    def _clamp(monitor, rx, ry, origin):
        width,height = round(WIDTH*rx),round(HEIGHT*ry)
        x,y = origin
        return (monitor.left+(monitor.width-width)//2 if width>=monitor.width else
                min(max(x,monitor.left),monitor.left+monitor.width-width),
                monitor.top+(monitor.height-height)//2 if height>=monitor.height else
                min(max(y,monitor.top),monitor.top+monitor.height-height))

from dataclasses import FrozenInstanceError
from types import SimpleNamespace
import unittest
from csos_host.view import DesktopView, Monitor, RenderedView


class Capture:
    """Only MSS I/O is controlled; real Pillow renders/resizes its BGRA pixels."""
    def __init__(self):
        self.calls = []
        self.color = bytes((0,255,0,0))

    def grab(self, region):
        self.calls.append(dict(region))
        width,height = region["width"],region["height"]
        return SimpleNamespace(size=(width,height),bgra=self.color*(width*height))


class Input:
    def __init__(self, x=420, y=230):
        self.position = x,y
        self.moves = []

    def cursor_pos(self):
        return self.position

    def set_cursor(self, x, y):
        self.position = x,y
        self.moves.append((x,y))


class SourceViewTests(unittest.TestCase):
    def setUp(self):
        self.capture = Capture(); self.input = Input()
        self.monitors = (Monitor(100,50,640,360),)

    def rendered(self, view, monitors=None):
        frame = view.render(self.capture,self.monitors if monitors is None else monitors,self.input,recenter=self.input.set_cursor)
        self.assertIsInstance(frame,RenderedView,"The production renderer must return pixels and their matching geometry")
        return frame

    def test_letterbox_capture_exact_paste_and_display_associated_touch(self):
        frame = self.rendered(DesktopView(False,False))
        self.assertEqual(frame.image.size,(320,240))
        self.assertEqual(self.capture.calls,[dict(left=100,top=50,width=640,height=360)])
        self.assertEqual(frame.geometry.origin,(100,-10))
        self.assertEqual(frame.geometry.destination,(0,30,320,180))
        self.assertEqual(frame.geometry.capture,(100,50,740,410))
        self.assertEqual((frame.zoom_count,frame.monitor_number,frame.ratio_x100),(3,1,200))
        self.assertEqual(frame.image.getpixel((10,20)),(0,0,0))
        self.assertEqual(frame.image.getpixel((10,40)),(0,255,0))
        self.assertEqual(frame.geometry.touch(0,30),(100,50))
        self.assertEqual(frame.geometry.touch(319,209),(738,408))
        for point in ((0,29),(0,210),(-1,30),(320,30),(0,240)):
            self.assertIsNone(frame.geometry.touch(*point))

    def test_stretch_applies_only_at_fit_and_zoom_starts_centered(self):
        view = DesktopView(True,False)
        fit = self.rendered(view)
        self.assertTrue(fit.stretch)
        self.assertEqual((fit.geometry.ratio_x,fit.geometry.ratio_y),(2,1.5))
        self.assertEqual(fit.geometry.destination,(0,0,320,240))
        self.assertEqual(fit.geometry.touch(319,239),(738,408))
        view.zoom(1); zoomed = self.rendered(view)
        self.assertFalse(zoomed.stretch); self.assertEqual(zoomed.geometry.origin,(180,50))
        self.assertEqual((zoomed.geometry.ratio_x,zoomed.geometry.ratio_y),(1.5,1.5))
        view.zoom(0); self.assertTrue(self.rendered(view).stretch)
        view.zoom(0); self.assertFalse(self.rendered(view).stretch)

    def test_delayed_pan_accumulates_with_same_displayed_scale_without_cursor_move(self):
        view = DesktopView(False,False); view.zoom(1)
        first = self.rendered(view)
        self.assertTrue(view.pan(first.geometry,32,0,dragging=False))
        second = self.rendered(view)
        self.assertEqual(second.geometry.origin,(228,50))
        self.assertTrue(view.pan(first.geometry,32,0,dragging=False))
        third = self.rendered(view)
        self.assertEqual(third.geometry.origin,(260,50))
        self.assertEqual(first.geometry.origin,(180,50)); self.assertEqual(self.input.moves,[])
        self.assertGreater(third.revision,first.revision)
        self.assertFalse(view.pan(first.geometry,0,0,dragging=False))

    def test_drag_stale_zoom_and_invalid_delta_never_pan(self):
        view = DesktopView(False,False); fit = self.rendered(view)
        self.assertFalse(view.pan(fit.geometry,32,0,dragging=False))
        view.zoom(1); first = self.rendered(view)
        self.assertFalse(view.pan(first.geometry,32,0,dragging=True))
        self.assertFalse(view.pan(first.geometry,33,0,dragging=False))
        view.zoom(1)
        self.assertFalse(view.pan(first.geometry,32,0,dragging=False))

    def test_pointer_follow_requires_previous_cursor_inside_both_axes(self):
        monitors = (Monitor(0,0,640,480),); self.input.position=(320,240)
        view = DesktopView(False,False); view.zoom(1)
        first = self.rendered(view,monitors)
        self.assertEqual(first.geometry.origin,(80,60))
        view.follow_pointer((600,500),(570,240),-30,-260)
        self.assertEqual(self.rendered(view,monitors).geometry.origin,(80,60))
        self.input.position=(570,240)
        view.follow_pointer((559,240),(570,240),11,0)
        followed = self.rendered(view,monitors)
        self.assertEqual(followed.geometry.origin,(91,60))
        self.assertGreater(followed.revision,first.revision)

    def test_monitor_selection_recenters_once_and_reports_one_based_number(self):
        monitors = self.monitors+(Monitor(-800,0,800,600),)
        view = DesktopView(False,False); first = self.rendered(view,monitors)
        view.next_monitor(); second = self.rendered(view,monitors)
        self.assertEqual(second.monitor_number,2)
        self.assertEqual(self.input.moves,[(-400,300)])
        self.assertEqual(first.geometry.monitor,self.monitors[0])
        self.rendered(view,monitors); self.assertEqual(self.input.moves,[(-400,300)])
        view.next_monitor(); self.assertEqual(self.rendered(view,monitors).monitor_number,1)

    def test_cursor_offscreen_hint_visibility_and_fresh_capture_pixels(self):
        self.input.position=(900,900); view = DesktopView(False,True); view.zoom(1)
        frame = self.rendered(view)
        self.assertEqual(frame.image.getpixel((315,235)),(255,220,0))
        view.set_cursor_visible(False)
        hidden = self.rendered(view)
        self.assertEqual(hidden.image.getpixel((315,235)),(0,255,0))
        self.assertFalse(hidden.cursor_visible)
        self.capture.color=bytes((255,0,0,0))
        blue = self.rendered(view)
        self.assertEqual(blue.image.getpixel((100,100)),(0,0,255))
        view.refresh(); self.assertGreater(self.rendered(view).revision,blue.revision)

    def test_returned_geometry_and_monitor_are_immutable(self):
        frame = self.rendered(DesktopView(False,False))
        with self.assertRaises(FrozenInstanceError):
            frame.geometry.ratio_x=7
        with self.assertRaises(FrozenInstanceError):
            frame.geometry.monitor.width=1

    def test_fit_retains_partly_clipped_software_cursor_at_monitor_edge(self):
        self.input.position=(-4,10)
        frame = self.rendered(DesktopView(False,True),(Monitor(0,0,640,480),))
        pixels = frame.image.crop((0,5,12,24)).tobytes()
        self.assertNotEqual(pixels,bytes((0,255,0))*(12*19))


if __name__ == "__main__":
    unittest.main()

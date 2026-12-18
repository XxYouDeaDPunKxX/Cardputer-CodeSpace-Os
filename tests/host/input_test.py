import struct
import threading
import unittest
from csos_host import protocol
from csos_host.frame_flow import FrameFlow
from csos_host.input import ControllerLease, InputSession, InputResult
from csos_host.view import DesktopView, Monitor
from view_test import Capture, Input


class Backend(Input):
    """Only OS injection/pointer observations are controlled."""
    def __init__(self):
        super().__init__(320,240)
        self.events = []; self.fail_key_release = False; self.fail_button_release = False
        self.fail_key_down = False; self.on_key = None

    def key(self, name, down):
        self.events.append(("key",name,down))
        if self.on_key: self.on_key(name,down)
        if (not down and self.fail_key_release) or (down and self.fail_key_down):
            raise OSError("Controlled OS key failure")

    def button(self, button, down):
        self.events.append(("button",button,down))
        if not down and self.fail_button_release:
            raise OSError("Controlled OS button failure")

    def wheel(self, vertical, horizontal):
        self.events.append(("wheel",vertical,horizontal))

    def release_transient(self):
        return True


class HostInputTests(unittest.TestCase):
    def setUp(self):
        self.context = protocol.RecordContext(0x12345678,15)
        self.backend = Backend(); self.capture = Capture(); self.view = DesktopView(False,False)
        self.frames = FrameFlow(); self.controller = ControllerLease()
        self.addCleanup(self.frames.close)
        self.owner = self.session()
        self.monitors = (Monitor(0,0,640,480),)
        self.presented()

    def session(self, context=None, lock=None):
        owner = InputSession(context or self.context,self.view,self.frames,self.controller,self.backend,lock)
        self.addCleanup(owner.close)
        return owner

    def presented(self):
        view = self.view.render(self.capture,self.monitors,self.backend)
        ticket = self.frames.begin(); self.frames.announce(ticket,view.geometry); self.frames.commit(ticket)
        self.assertTrue(self.frames.acknowledge(ticket.frame))
        return ticket.frame,view

    def send(self, kind, payload, owner=None, context=None):
        context = context or self.context
        header = protocol.RecordHeader(ord(kind),len(payload),context.session)
        return (owner or self.owner).handle(header,payload)

    def test_recenter_preserves_current_controller_and_closed_input_is_inert(self):
        self.assertTrue(self.owner.claim())
        self.assertTrue(self.owner.recenter(70,80))
        self.assertEqual(self.backend.position,(70,80))
        self.assertIs(self.controller.owner,self.owner)
        self.assertTrue(self.owner.close())
        self.assertFalse(self.owner.recenter(90,100))
        self.assertEqual(self.backend.position,(70,80))

    def test_unclaimed_recenter_serializes_competing_claim_until_native_motion_finishes(self):
        entered=threading.Event();release=threading.Event();attempted=threading.Event();claimed=threading.Event()
        original=self.backend.set_cursor
        def move(x,y):
            entered.set()
            if not release.wait(2):raise TimeoutError('Recenter native boundary')
            original(x,y)
        self.backend.set_cursor=move
        recentered=[];claim_result=[];other=object()
        motion=threading.Thread(target=lambda:recentered.append(self.owner.recenter(70,80)))
        def claim():
            attempted.set();claim_result.append(self.controller.claim(other));claimed.set()
        contender=threading.Thread(target=claim)
        motion.start()
        try:
            self.assertTrue(entered.wait(1));contender.start();self.assertTrue(attempted.wait(1))
            self.assertFalse(claimed.wait(.05),'A native move must finish before another owner is admitted')
        finally:
            release.set();motion.join(2)
            if contender.ident is not None:contender.join(2)
        self.assertFalse(motion.is_alive());self.assertFalse(contender.is_alive())
        self.assertEqual(recentered,[True]);self.assertEqual(claim_result,[True])
        self.assertEqual(self.backend.position,(70,80));self.assertIs(self.controller.owner,other)
        self.assertTrue(self.controller.release(other))

    def test_repeated_extended_keys_and_buttons_are_released_by_their_owner(self):
        for payload in (b"\1ctrl",b"\1f12",b"\1f12",b"\0f12"):
            self.assertEqual(self.send("K",payload),InputResult.Applied)
        self.assertEqual(self.send("B",b"\2\1"),InputResult.Applied)
        self.assertTrue(self.owner.close())
        self.assertEqual(self.backend.events,[("key","ctrl",True),("key","f12",True),
            ("key","f12",True),("key","f12",False),("button",2,True),("key","ctrl",False),("button",2,False)])
        self.assertEqual(self.send("K",b"\1a"),InputResult.Ignored)

    def test_media_cleanup_gate_releases_held_input_but_keeps_controller_authority(self):
        self.assertEqual(self.send('K',b'\1ctrl'),InputResult.Applied)
        self.assertFalse(self.owner.close(release_controller=False))
        self.assertEqual(self.backend.events,[('key','ctrl',True),('key','ctrl',False)])
        other=self.session(protocol.RecordContext(2,15))
        self.assertEqual(self.send('K',b'\1a',other,protocol.RecordContext(2,15)),InputResult.ControllerDenied)
        self.assertTrue(self.owner.close())
        self.assertEqual(self.send('K',b'\1a',other,protocol.RecordContext(2,15)),InputResult.Applied)

    def test_competing_session_is_denied_until_held_input_has_been_released(self):
        other = self.session(protocol.RecordContext(2,15))
        self.assertEqual(self.send("K",b"\1shift"),InputResult.Applied)
        self.assertEqual(self.send("K",b"\1a",other,protocol.RecordContext(2,15)),InputResult.ControllerDenied)
        self.assertTrue(other.close())
        replacement = self.session(protocol.RecordContext(3,15))
        self.assertEqual(self.send("B",b"\0\1",replacement,protocol.RecordContext(3,15)),InputResult.ControllerDenied)
        self.assertTrue(self.owner.close())
        self.assertEqual(self.send("B",b"\0\1",replacement,protocol.RecordContext(3,15)),InputResult.Applied)
        self.assertEqual(self.backend.events[-2:],[("key","shift",False),("button",0,True)])

    def test_relative_motion_keeps_fractional_scale_clamps_and_resets_after_external_move(self):
        self.assertIsNotNone(getattr(self.view,"geometry",None),"Pointer scale must use the actual rendered geometry")
        for _ in range(4): self.assertEqual(self.send("M",struct.pack("<hh",1,0)),InputResult.Applied)
        self.assertEqual(self.backend.position,(321,240))
        self.backend.position=(500,470)
        self.assertEqual(self.send("M",struct.pack("<hh",8,8)),InputResult.Applied)
        self.assertEqual(self.backend.position,(502,472))
        self.send("M",struct.pack("<hh",32767,32767))
        self.assertEqual(self.backend.position,(639,479))
        self.send("M",struct.pack("<hh",-32768,-32768))
        self.assertEqual(self.backend.position,(0,0))

    def test_wheel_preserves_signed_vertical_horizontal_values(self):
        self.assertEqual(self.send("W",struct.pack("<bb",-2,3)),InputResult.Applied)
        self.assertEqual(self.backend.events,[("wheel",-2,3)])

    def test_unknown_key_names_have_no_effect_or_controller_claim(self):
        for index in range(200):
            self.assertEqual(self.send("K",b"\1"+f"unknown{index}".encode()),InputResult.Ignored)
        self.assertEqual(self.backend.events,[])
        other=self.session(protocol.RecordContext(2,15))
        self.assertEqual(self.send("K",b"\1a",other,protocol.RecordContext(2,15)),InputResult.Applied)

    def test_touch_uses_retained_frame_geometry_and_ignores_black_bars(self):
        self.monitors=(Monitor(100,50,640,360),)
        frame_id,rendered = self.presented()
        self.view.zoom(1); self.presented()
        self.assertEqual(self.send("D",struct.pack("<IHHB",frame_id,319,209,1)),InputResult.Applied)
        self.assertEqual(self.backend.moves[-1],(738,408))
        self.assertEqual(self.backend.events,[('button',1,True),('button',1,False)])
        count=len(self.backend.events)
        self.assertEqual(self.send("D",struct.pack("<IHHB",frame_id,0,29,0)),InputResult.Ignored)
        self.assertEqual(len(self.backend.events),count)
        self.assertEqual(rendered.geometry.touch(319,209),(738,408))

    def test_missing_touch_requests_refresh_without_claiming_controller(self):
        before=self.view.render(self.capture,self.monitors,self.backend).revision
        self.assertEqual(self.send("D",struct.pack("<IHHB",999,0,0,0)),InputResult.Refresh)
        self.assertGreater(self.view.render(self.capture,self.monitors,self.backend).revision,before)
        other=self.session(protocol.RecordContext(2,15))
        self.assertEqual(self.send("K",b"\1a",other,protocol.RecordContext(2,15)),InputResult.Applied)

    def test_pan_uses_real_history_without_lease_or_cursor_and_refuses_drag(self):
        self.view.zoom(1); frame_id,_=self.presented()
        self.assertEqual(self.send("V",struct.pack("<Ihh",frame_id,32,0)),InputResult.Applied)
        self.assertEqual(self.backend.moves,[])
        other=self.session(protocol.RecordContext(2,15))
        self.assertEqual(self.send("K",b"\1a",other,protocol.RecordContext(2,15)),InputResult.Applied)
        self.assertTrue(other.close())
        self.send("B",b"\0\1")
        self.assertEqual(self.send("V",struct.pack("<Ihh",frame_id,32,0)),InputResult.Ignored)
        self.send("B",b"\0\0"); self.view.zoom(1)
        self.assertEqual(self.send("V",struct.pack("<Ihh",frame_id,32,0)),InputResult.Ignored)

    def test_invalid_identity_capability_shape_and_kind_have_no_os_side_effect(self):
        with self.assertRaises(protocol.ProtocolError):
            self.owner.handle(protocol.RecordHeader(ord('K'),2,999),b"\1a")
        for kind,payload in (("B",b"\3\1"),("K",b"\2a"),("M",b"\0"),("P",b"")):
            with self.subTest(kind=kind),self.assertRaises(protocol.ProtocolError): self.send(kind,payload)
        basic=self.session(protocol.RecordContext(2,3))
        with self.assertRaises(protocol.ProtocolError):
            self.send("D",struct.pack("<IHHB",1,0,0,0),basic,protocol.RecordContext(2,3))
        self.assertEqual(self.backend.events,[]); self.assertEqual(self.backend.moves,[])

    def test_failed_release_retains_controller_and_failed_down_is_cleaned(self):
        self.send("K",b"\1ctrl"); self.send("B",b"\0\1")
        self.backend.fail_key_release=True
        self.assertFalse(self.owner.close())
        self.assertIn(("button",0,False),self.backend.events)
        other=self.session(protocol.RecordContext(2,15))
        self.assertEqual(self.send("K",b"\1a",other,protocol.RecordContext(2,15)),InputResult.ControllerDenied)
        self.assertEqual(self.send("K",b"\1x"),InputResult.Ignored)
        self.backend.fail_key_release=False; self.assertTrue(self.owner.close())
        self.backend.fail_key_down=True
        with self.assertRaises(OSError): self.send("K",b"\1a",other,protocol.RecordContext(2,15))
        self.assertEqual(self.send("B",b"\0\1",other,protocol.RecordContext(2,15)),InputResult.Ignored)
        self.backend.fail_key_down=False; self.assertTrue(other.close())
        self.assertEqual(self.backend.events[-1],("key","a",False))

    def test_failed_touch_release_keeps_button_and_controller_for_cleanup_retry(self):
        self.backend.fail_button_release=True
        with self.assertRaises(OSError): self.send("D",struct.pack("<IHHB",1,5,5,0))
        self.assertFalse(self.owner.close())
        other=self.session(protocol.RecordContext(2,15))
        self.assertEqual(self.send("K",b"\1a",other,protocol.RecordContext(2,15)),InputResult.ControllerDenied)
        self.backend.fail_button_release=False; self.assertTrue(self.owner.close())
        self.assertEqual(self.send("K",b"\1a",other,protocol.RecordContext(2,15)),InputResult.Applied)

    def test_close_serializes_with_inflight_input_and_keeps_lease_until_release(self):
        started,proceed,closed=threading.Event(),threading.Event(),threading.Event()
        failures=[]
        def delayed(name,down):
            if down:
                started.set()
                if not proceed.wait(2): raise TimeoutError("Test injection barrier")
        self.backend.on_key=delayed
        def inject():
            try: self.send("K",b"\1shift")
            except Exception as error: failures.append(error)
        def close():
            try: self.assertTrue(self.owner.close())
            except Exception as error: failures.append(error)
            finally: closed.set()
        sender=threading.Thread(target=inject,daemon=True); sender.start()
        self.addCleanup(sender.join,1); self.addCleanup(proceed.set)
        self.assertTrue(started.wait(1))
        closer=threading.Thread(target=close,daemon=True); closer.start(); self.addCleanup(closer.join,1)
        self.assertFalse(closed.wait(.02))
        other=self.session(protocol.RecordContext(2,15))
        self.assertEqual(self.send("K",b"\1a",other,protocol.RecordContext(2,15)),InputResult.ControllerDenied)
        proceed.set(); self.assertTrue(closed.wait(1)); sender.join(1); closer.join(1)
        self.backend.on_key=None; self.assertEqual(failures,[])
        self.assertEqual(self.backend.events,[("key","shift",True),("key","shift",False)])
        self.assertEqual(self.send("K",b"\1a",other,protocol.RecordContext(2,15)),InputResult.Applied)


if __name__ == "__main__":
    unittest.main()

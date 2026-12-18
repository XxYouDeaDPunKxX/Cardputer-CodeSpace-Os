from types import SimpleNamespace
import struct
import unittest
from unittest.mock import patch
from mss.screenshot import ScreenShot
from Xlib import X
from csos_host.linux_desktop import DesktopBackendError, MssCapture, X11Backend, open_capture, open_input
from csos_host.view import DesktopView, Monitor
from csos_host import protocol
from csos_host.frame_flow import FrameFlow
from csos_host.input import InputSession, ControllerLease, InputResult
from view_test import Input


class CaptureHandle:
    def __init__(self):
        self.monitors=[dict(left=-100,top=0,width=740,height=480),dict(left=0,top=0,width=640,height=480)]
        self.closed=0; self.fail_close=False

    def grab(self, region):
        return ScreenShot(bytearray((0,0,255,0))*(region['width']*region['height']),region)

    def close(self):
        self.closed+=1
        if self.fail_close: raise OSError("Controlled MSS cleanup failure")


class Connection:
    """X server/transport I/O only; XTEST requests are serialized by real Xlib."""
    def __init__(self):
        self.display=self; self.requests=[]; self.position=(12,34); self.handler=None
        self.closed=0; self.syncs=0; self.xtest=True; self.fail_sync=False; self.fail_close=False
        self.async_error=False; self.release_error=False

    def has_extension(self, name):
        return name=="XTEST" and self.xtest

    def screen(self):
        return SimpleNamespace(root=SimpleNamespace(query_pointer=lambda:SimpleNamespace(root_x=self.position[0],root_y=self.position[1])))

    def keysym_to_keycode(self, keysym):
        return {ord('a'):38,0xffe3:37,0xffc9:96}.get(keysym,0)

    def get_extension_major(self, name):
        assert name=="XTEST"; return 130

    def send_request(self, request, wait):
        self.requests.append(request._binary)

    def set_error_handler(self, handler):
        self.handler=handler

    def sync(self):
        self.syncs+=1
        if self.fail_sync: raise OSError("Controlled X connection failure")
        if self.async_error or (self.release_error and self.requests[-1][4]==X.ButtonRelease):
            self.handler(RuntimeError("Controlled X server error"),None)

    def close(self):
        self.closed+=1
        if self.fail_close: raise OSError("Controlled X cleanup failure")


class LinuxDesktopAdapterTests(unittest.TestCase):
    def test_mss_physical_monitor_copy_actual_screenshot_and_real_pillow_view(self):
        handle=CaptureHandle(); capture=MssCapture(handle)
        self.assertEqual(capture.monitors(),(Monitor(0,0,640,480),))
        handle.monitors[1]['width']=800
        self.assertEqual(capture.monitors(),(Monitor(0,0,800,480),))
        frame=DesktopView(True,False).render(capture,capture.monitors(),Input())
        self.assertEqual(frame.image.getpixel((100,100)),(255,0,0))
        self.assertTrue(capture.close()); self.assertTrue(capture.close()); self.assertEqual(handle.closed,1)
        with self.assertRaises(DesktopBackendError): capture.grab(dict(left=0,top=0,width=1,height=1))

    def test_mss_aggregate_fallback_and_cleanup_retry_remain_explicit(self):
        handle=CaptureHandle(); handle.monitors=handle.monitors[:1]; capture=MssCapture(handle)
        self.assertEqual(capture.monitors(),(Monitor(-100,0,740,480),))
        handle.fail_close=True; self.assertFalse(capture.close())
        handle.fail_close=False; self.assertTrue(capture.close()); self.assertEqual(handle.closed,2)
        handle=CaptureHandle(); handle.fail_close=True
        with self.assertRaises(DesktopBackendError):
            with MssCapture(handle): pass

    def test_actual_xtest_key_button_motion_bytes_and_pointer_observation(self):
        connection=Connection(); backend=X11Backend(connection)
        self.assertEqual(backend.cursor_pos(),(12,34))
        backend.key('ctrl',True); backend.key('f12',False); backend.key('a',True)
        backend.button(0,True); backend.button(1,False); backend.button(2,True)
        backend.set_cursor(-12,345)
        self.assertEqual([(packet[0],packet[1],packet[4],packet[5]) for packet in connection.requests],
                         [(130,2,X.KeyPress,37),(130,2,X.KeyRelease,96),(130,2,X.KeyPress,38),
                          (130,2,X.ButtonPress,1),(130,2,X.ButtonRelease,3),(130,2,X.ButtonPress,2),(130,2,X.MotionNotify,0)])
        self.assertEqual(struct.unpack_from('=hh',connection.requests[-1],24),(-12,345))
        self.assertEqual(connection.syncs,len(connection.requests))
        self.assertTrue(backend.close()); self.assertTrue(backend.close()); self.assertEqual(connection.closed,1)
        with self.assertRaises(DesktopBackendError): backend.key('a',False)

    def test_wheel_uses_source_vertical_horizontal_buttons_and_balanced_releases(self):
        connection=Connection(); backend=X11Backend(connection)
        backend.wheel(-2,1)
        self.assertEqual([(data[4],data[5]) for data in connection.requests],
                         [(X.ButtonPress,5),(X.ButtonRelease,5),(X.ButtonPress,5),(X.ButtonRelease,5),
                          (X.ButtonPress,7),(X.ButtonRelease,7)])
        self.assertTrue(backend.release_transient()); self.assertTrue(backend.close())

    def test_missing_xtest_rejects_adapter_and_closes_partial_connection(self):
        connection=Connection(); connection.xtest=False
        with self.assertRaises(DesktopBackendError): X11Backend(connection)
        self.assertEqual(connection.closed,1)

    def test_partial_x_startup_cleanup_failure_keeps_an_explicit_retry_owner(self):
        connection=Connection(); connection.xtest=False; connection.fail_close=True
        with self.assertRaises(DesktopBackendError) as failure: X11Backend(connection)
        resource=failure.exception.resource
        self.assertIsInstance(resource,X11Backend); self.assertFalse(resource.close())
        connection.fail_close=False; self.assertTrue(resource.close()); self.assertEqual(connection.closed,3)

    def test_async_x_error_or_sync_failure_cannot_report_successful_input(self):
        connection=Connection(); backend=X11Backend(connection)
        connection.async_error=True
        with self.assertRaises(DesktopBackendError): backend.key('a',True)
        connection.async_error=False; connection.fail_sync=True
        with self.assertRaises(OSError): backend.button(0,False)
        connection.fail_sync=False; self.assertTrue(backend.close())

    def test_failed_wheel_release_is_retained_and_retried_before_close(self):
        connection=Connection(); backend=X11Backend(connection); connection.release_error=True
        with self.assertRaises(DesktopBackendError): backend.wheel(1,0)
        self.assertFalse(backend.release_transient()); self.assertFalse(backend.close()); self.assertEqual(connection.closed,0)
        connection.release_error=False; self.assertTrue(backend.release_transient())
        self.assertEqual(connection.requests[-1][4:6],bytes([X.ButtonRelease,4]))
        connection.fail_close=True; self.assertFalse(backend.close()); connection.fail_close=False
        self.assertTrue(backend.close()); self.assertEqual(connection.closed,2)

    def test_actual_input_owner_retains_controller_until_failed_native_wheel_release_succeeds(self):
        connection=Connection(); backend=X11Backend(connection); connection.release_error=True
        view=DesktopView(False,False); frames=FrameFlow(); controller=ControllerLease()
        context=protocol.RecordContext(1,3)
        owner=InputSession(context,view,frames,controller,backend)
        other=InputSession(context,view,frames,controller,backend)
        self.addCleanup(backend.close); self.addCleanup(other.close); self.addCleanup(owner.close)
        with self.assertRaises(DesktopBackendError):
            owner.handle(protocol.RecordHeader(ord('W'),2,1),b'\1\0')
        self.assertFalse(owner.close(),"Transient wheel release must finish before the controller is reusable")
        self.assertEqual(other.handle(protocol.RecordHeader(ord('K'),2,1),b'\1a'),InputResult.ControllerDenied)
        connection.release_error=False
        self.assertTrue(owner.close())
        self.assertEqual(other.handle(protocol.RecordHeader(ord('K'),2,1),b'\1a'),InputResult.Applied)
        self.assertTrue(other.close()); self.assertTrue(backend.close())

    def test_invalid_key_button_coordinate_or_wheel_never_sends_xtest_request(self):
        connection=Connection(); backend=X11Backend(connection)
        backend.key('unknown',True); backend.key('z',True) # missing keysym binding has no native event
        for action in (lambda:backend.button(3,True),lambda:backend.set_cursor(-32769,0),
                       lambda:backend.set_cursor(0,32768),lambda:backend.wheel(128,0)):
            with self.assertRaises(ValueError): action()
        self.assertEqual(connection.requests,[]); self.assertTrue(backend.close())

    def test_factories_require_linux_and_explicit_display_without_touching_pc(self):
        with patch('sys.platform','win32'):
            for factory in (open_capture,open_input):
                with self.assertRaises(DesktopBackendError): factory(':77')
        with patch('sys.platform','linux'):
            for factory in (open_capture,open_input):
                for name in ('',None,'bad\nname'):
                    with self.assertRaises(ValueError): factory(name)
            handle=CaptureHandle(); connection=Connection()
            with patch('csos_host.linux_desktop.MSS',return_value=handle) as mss_open,patch('Xlib.display.Display',return_value=connection) as x_open:
                capture=open_capture(':77'); backend=open_input(':77')
                self.assertIsInstance(capture,MssCapture); self.assertIsInstance(backend,X11Backend)
                mss_open.assert_called_once_with(display=':77'); x_open.assert_called_once_with(':77')
                self.assertTrue(capture.close()); self.assertTrue(backend.close())


if __name__ == '__main__':
    unittest.main()

import threading
import unittest
from csos_host.frame_flow import FrameFlow, FrameTicket, FrameStateError
from csos_host.view import Monitor, ViewGeometry

FIT = ViewGeometry(Monitor(0,0,640,480),0,0,2,2,(0,0),(0,0,640,480),(0,0,320,240))
ZOOM = ViewGeometry(Monitor(0,0,640,480),0,1,1.5,1.5,(80,60),(80,60,560,420),(0,0,320,240))


class FrameFlowTests(unittest.TestCase):
    def flow(self):
        result = FrameFlow(); self.addCleanup(result.close); return result

    def sent(self, flow, geometry=FIT):
        ticket = flow.begin(); self.assertIsInstance(ticket,FrameTicket)
        flow.announce(ticket,geometry); flow.commit(ticket); return ticket

    def waiter(self, flow):
        entered, returned = threading.Event(),threading.Event()
        result = []; failures = []
        def produce():
            entered.set()
            try: result.append(flow.begin())
            except Exception as error: failures.append(error)
            finally: returned.set()
        thread = threading.Thread(target=produce,daemon=True); thread.start()
        self.addCleanup(thread.join,1); self.addCleanup(flow.close)
        self.assertTrue(entered.wait(1))
        return thread,returned,result,failures

    def test_sequential_frame_send_commit_and_cumulative_ack(self):
        flow = self.flow(); first = self.sent(flow); second = self.sent(flow,ZOOM)
        self.assertEqual((first.frame,second.frame,flow.announced_frame,flow.committed_frame),(1,2,2,2))
        self.assertIs(flow.geometry(1),FIT); self.assertIs(flow.geometry(2),ZOOM)
        self.assertTrue(flow.acknowledge(2)); self.assertFalse(flow.acknowledge(1))
        self.assertEqual(self.sent(flow).frame,3)

    def test_early_ack_during_f_write_does_not_commit_a_send(self):
        flow = self.flow(); ticket = flow.begin(); self.assertIsInstance(ticket,FrameTicket)
        flow.announce(ticket,FIT)
        self.assertEqual((flow.announced_frame,flow.committed_frame),(1,0))
        self.assertTrue(flow.acknowledge(1)); self.assertIs(flow.geometry(1),FIT)
        with self.assertRaises(FrameStateError): flow.begin()
        flow.commit(ticket); self.assertEqual(flow.committed_frame,1)

    def test_invalid_ack_cannot_unblock_third_frame_but_matching_credit_does(self):
        flow = self.flow(); self.sent(flow); self.sent(flow)
        thread,returned,result,failures = self.waiter(flow)
        for invalid in (0,-1,3,0x100000000,None,True):
            self.assertFalse(flow.acknowledge(invalid))
        self.assertFalse(returned.wait(.02))
        self.assertTrue(flow.acknowledge(1)); self.assertTrue(returned.wait(1)); thread.join(1)
        self.assertEqual(failures,[]); self.assertEqual(result[0].frame,3)

    def test_close_wakes_producer_and_discards_old_geometry_ack_and_pending_frame(self):
        flow = self.flow(); self.sent(flow); self.sent(flow)
        thread,returned,result,failures = self.waiter(flow)
        self.assertFalse(returned.wait(.02)); flow.close()
        self.assertTrue(returned.wait(1)); thread.join(1)
        self.assertEqual((result,failures),([None],[]))
        self.assertIsNone(flow.geometry(1)); self.assertFalse(flow.acknowledge(2)); self.assertIsNone(flow.begin())
        flow.close()

    def test_failed_send_aborts_history_without_a_partial_commit_or_reuse(self):
        flow = self.flow(); ticket = flow.begin(); self.assertIsInstance(ticket,FrameTicket)
        flow.announce(ticket,FIT); flow.abort(ticket)
        self.assertEqual(flow.committed_frame,0)
        self.assertIsNone(flow.geometry(1)); self.assertFalse(flow.acknowledge(1)); self.assertIsNone(flow.begin())
        with self.assertRaises(FrameStateError): flow.commit(ticket)
        flow.abort(ticket)  # closed cleanup is idempotent

    def test_foreign_stale_and_unannounced_tickets_cannot_change_frame_progress(self):
        flow = self.flow(); ticket = flow.begin(); self.assertIsInstance(ticket,FrameTicket)
        foreign = FrameTicket(ticket.frame)
        with self.assertRaises(FrameStateError): flow.announce(foreign,FIT)
        with self.assertRaises(FrameStateError): flow.commit(ticket)
        flow.announce(ticket,FIT)
        with self.assertRaises(FrameStateError): flow.announce(ticket,ZOOM)
        with self.assertRaises(FrameStateError): flow.commit(foreign)
        flow.commit(ticket)
        second = flow.begin(); self.assertIsInstance(second,FrameTicket)
        with self.assertRaises(FrameStateError): flow.abort(ticket)
        flow.announce(second,ZOOM); flow.commit(second)
        self.assertIs(flow.geometry(1),FIT); self.assertIs(flow.geometry(2),ZOOM)

    def test_history_retains_128_exact_immutable_geometries_after_ack(self):
        flow = self.flow()
        for frame in range(1,131):
            ticket = self.sent(flow,FIT if frame%2 else ZOOM)
            self.assertEqual(ticket.frame,frame); self.assertTrue(flow.acknowledge(frame))
        self.assertIsNone(flow.geometry(1)); self.assertIsNone(flow.geometry(2))
        self.assertIs(flow.geometry(3),FIT); self.assertIs(flow.geometry(130),ZOOM)
        self.assertFalse(flow.acknowledge(130)); self.assertIsNone(flow.geometry(131))

    def test_unchanged_capture_returns_reservation_without_advancing_or_closing(self):
        flow = self.flow(); ticket = flow.begin(); self.assertIsInstance(ticket,FrameTicket)
        flow.discard(ticket)
        self.assertEqual((flow.announced_frame,flow.committed_frame),(0,0))
        self.assertIsNone(flow.geometry(1)); self.assertFalse(flow.acknowledge(1))
        try:
            first = self.sent(flow)
        except FrameStateError as error:
            self.fail(f"Unchanged capture retained its producer reservation: {error}")
        self.assertEqual(first.frame,1)
        with self.assertRaises(FrameStateError): flow.discard(ticket)
        second = flow.begin(); self.assertIsInstance(second,FrameTicket)
        flow.announce(second,FIT)
        with self.assertRaises(FrameStateError): flow.discard(second)
        flow.commit(second); self.assertEqual(flow.committed_frame,2)

    def test_waiting_video_producer_cannot_be_replaced_by_a_second_begin(self):
        flow = self.flow(); self.sent(flow); self.sent(flow)
        first,returned,values,failures = self.waiter(flow)
        self.assertFalse(returned.wait(.02))
        other,other_returned,other_values,other_failures = self.waiter(flow)
        self.assertTrue(other_returned.wait(1),"Second producer must be rejected while the first waits for credit")
        self.assertEqual(other_values,[]); self.assertIsInstance(other_failures[0],FrameStateError)
        self.assertTrue(flow.acknowledge(1)); self.assertTrue(returned.wait(1))
        first.join(1); other.join(1)
        self.assertEqual(failures,[]); flow.announce(values[0],FIT); flow.commit(values[0])


class ImageAdmissionTests(unittest.TestCase):
    def test_limit_is_cumulative_and_freed_slots_cannot_exceed_two(self):
        from csos_host.frame_flow import ImageAdmission,FrameStateError
        flow=ImageAdmission()
        for invalid in (0,1,3,True,4294967298):
            with self.assertRaises(FrameStateError):flow.grant(invalid)
        self.assertTrue(flow.grant(2));self.assertTrue(flow.begin());self.assertTrue(flow.begin())
        self.assertFalse(flow.grant(2))
        with self.assertRaises(FrameStateError):flow.grant(5)
        self.assertTrue(flow.grant(4));self.assertFalse(flow.grant(3))
        self.assertTrue(flow.begin());self.assertTrue(flow.begin());flow.close()
        self.assertFalse(flow.grant(6));self.assertFalse(flow.begin())

    def test_counter_exhaustion_fails_instead_of_wrapping_or_reopening(self):
        from csos_host.frame_flow import ImageAdmission,FrameStateError
        flow=ImageAdmission();flow._sent=0xffffffff;flow._limit=0x100000001
        with self.assertRaises(FrameStateError):flow.begin()
        self.assertFalse(flow.begin());self.assertFalse(flow.grant(0x100000001))


if __name__ == "__main__":
    unittest.main()

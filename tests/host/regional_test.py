import io
import random
from threading import RLock
import unittest
from PIL import Image
from csos_host.images import encode_jpeg, regions_for_tiles
from csos_host.regional import choose_region_encoding, RegionalPlanner
from csos_host.view import DesktopView
from csos_host.frame_flow import FrameFlow
from video_test import PanelCapture
from view_test import Input


def encoded_cost(parts):
    return (sum(20+len(p.payload) for p in parts),
            sum((p.box[2]-p.box[0])*(p.box[3]-p.box[1]) for p in parts),len(parts))


class AdaptiveSourceTests(unittest.TestCase):
    def test_textured_edge_columns_reduce_all_three_actual_costs(self):
        image=Image.frombytes('RGB',(320,240),random.Random(71).randbytes(320*240*3))
        tiles={(x,y) for y in range(15) for x in (0,9)}
        coarse=regions_for_tiles(tiles);old=[p for box in coarse for p in encode_jpeg(image,box,70,0)]
        boxes,parts=choose_region_encoding(image,tiles,70,0,8192)
        self.assertNotEqual(boxes,coarse)
        self.assertTrue(all(a<=b for a,b in zip(encoded_cost(parts),encoded_cost(old))))
        self.assertLess(encoded_cost(parts),encoded_cost(old))
        self.assertEqual(sum((r-l)*(b-t) for l,t,r,b in boxes),32*240*2)
        for part in parts:
            with Image.open(io.BytesIO(part.payload)) as encoded:
                encoded.load();self.assertEqual(encoded.size,(part.box[2]-part.box[0],part.box[3]-part.box[1]))

    def test_extra_jpeg_count_or_bytes_rejects_smaller_pixel_footprint(self):
        image=Image.new('RGB',(320,240),(180,180,180));tiles={(0,0),(9,0)}
        coarse=regions_for_tiles(tiles)
        boxes,parts=choose_region_encoding(image,tiles,70,0,8192)
        self.assertEqual(boxes,coarse);self.assertEqual(len(parts),1)

    def test_contiguous_geometry_and_empty_dirty_keep_the_same_encoding(self):
        image=Image.new('RGB',(320,240),(0,255,0));tiles={(x,y) for y in range(3) for x in range(4)}
        boxes,parts=choose_region_encoding(image,tiles,70,0,8192)
        self.assertEqual(boxes,regions_for_tiles(tiles));self.assertEqual([p.box for p in parts],boxes)
        self.assertEqual(choose_region_encoding(image,set(),70,0,8192),([],[]))


class RegionalSourceTests(unittest.TestCase):
    def setUp(self):
        self.owner=RegionalPlanner(RLock())
        self.capture=PanelCapture();self.view=DesktopView(False,False);self.input=Input(160,120)
        self.frame=self.view.render(self.capture,self.capture.monitors(),self.input)

    def plan(self, dirty, lowq=(), *, now=0., full=False, cursor=(160,120)):
        return self.owner.plan(self.frame,set(dirty),set(lowq),(70,0),now,full,cursor)

    def test_local_repeated_motion_gets_cheap_jpeg_while_static_island_recovers(self):
        self.plan({(0,0)},now=0.)
        moving=self.plan({(0,0)},now=.1)
        self.assertEqual([(r.cause,r.part.quality,r.part.subsampling) for r in moving],[('content',40,2)])
        self.plan({(7,8)},now=.11);self.plan({(7,8)},now=.2)
        records=self.plan({(0,0)},{(0,0),(7,8)},now=.46)
        self.assertTrue(any(r.cause=='content' and r.part.quality==40 for r in records))
        repairs=[r for r in records if r.cause=='jpeg_refine']
        self.assertEqual([r.part.box for r in repairs],[(224,128,256,144)])

    def test_broad_motion_does_not_spend_bandwidth_repairing_static_gaps(self):
        dirty={(x,y) for y in range(5) for x in range(10)}
        self.plan({(8,10)},now=0.)
        records=self.plan(dirty,{(8,10)},now=1.)
        self.assertTrue(records);self.assertTrue(all(r.cause=='content' and r.part.quality==40 for r in records))

    def test_oldest_ten_cells_refine_without_clean_gaps_and_with_actual_wire_bound(self):
        old={(x,0) for x in (0,2,4,6,8)};new={(x,2) for x in range(10)}
        self.plan(old,now=0.);self.plan(new,now=.1)
        records=self.plan(set(),old|new,now=.4)
        self.assertTrue(all(r.cause=='jpeg_refine' for r in records))
        self.assertLessEqual(sum(20+len(r.part.payload) for r in records),4096)
        area=sum((r.part.box[2]-r.part.box[0])*(r.part.box[3]-r.part.box[1]) for r in records)
        self.assertEqual(area,10*32*16)
        self.assertEqual([r.part.box for r in records[:5]],[(x*32,0,(x+1)*32,16) for x in (0,2,4,6,8)])

    def test_cursor_footprints_do_not_become_motion_and_geometry_resets_history(self):
        self.view.set_cursor_visible(True);self.frame=self.view.render(self.capture,self.capture.monitors(),self.input)
        self.plan({(0,0)},cursor=(1,1),now=0.)
        records=self.plan({(0,0),(1,0)},cursor=(33,1),now=.1)
        self.assertTrue(all(r.part.quality==70 for r in records))
        self.view.refresh();self.frame=self.view.render(self.capture,self.capture.monitors(),self.input)
        records=self.plan({(0,0)},now=.2,full=True)
        self.assertTrue(all(r.cause=='content' and r.part.quality==70 for r in records))

    def test_sent_and_completed_metrics_require_successful_f_and_accepted_ack(self):
        records=self.plan({(0,0)},full=True)
        self.assertEqual(self.owner.snapshot()['counts']['planned']['content'],1)
        for r in records:self.owner.record_sent(r.cause,r.part,0.)
        self.assertGreater(self.owner.snapshot()['bytes']['content'],0)
        self.assertEqual(self.owner.snapshot()['counts']['sent']['content'],0)
        flow=FrameFlow();self.addCleanup(flow.close);ticket=flow.begin();flow.announce(ticket,self.frame.geometry)
        self.assertTrue(flow.acknowledge(1));self.assertFalse(flow.fully_acknowledged)
        self.assertEqual(self.owner.snapshot()['counts']['completed']['content'],0)
        flow.commit(ticket);self.owner.frame_sent(1,{'content'});self.owner.complete_through(flow.acknowledged_frame)
        snapshot=self.owner.snapshot()
        self.assertEqual(snapshot['counts']['completed']['content'],1)
        self.assertEqual(snapshot['batches'],{'sent':1,'completed':1})
        self.assertFalse(flow.acknowledge(999));self.owner.complete_through(flow.acknowledged_frame)
        self.assertEqual(snapshot,self.owner.snapshot())
        snapshot['counts']['completed']['content']=999
        self.assertEqual(self.owner.snapshot()['counts']['completed']['content'],1)

    def test_pending_region_progress_has_the_source_two_frame_bound(self):
        self.owner.frame_sent(1,{'content'});self.owner.frame_sent(2,{'jpeg_refine'})
        with self.assertRaises(ValueError):self.owner.frame_sent(3,{'content'})
        self.assertEqual(self.owner.snapshot()['pending_frames'],(1,2))
        self.owner.complete_through(1);self.owner.frame_sent(3,{'lossless'})
        self.assertEqual(self.owner.snapshot()['pending_frames'],(2,3))


if __name__=='__main__':unittest.main()

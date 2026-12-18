import random
import unittest
import zlib
from PIL import Image
from csos_host.lossless import LosslessRepair
from csos_host.images import covered_tiles


class SourceLosslessTests(unittest.TestCase):
    def setUp(self):
        self.owner=LosslessRepair()
        self.image=Image.new('RGB',(320,240),(255,0,0))

    def jpeg(self, boxes=((0,0,320,240),), *, revision=1, now=0., wire_bytes=4096):
        self.owner.jpeg_sent(revision,self.image.tobytes(),boxes,wire_bytes,now)

    def batch(self, *, now=.3, revision=1, activity_at=0., ack=True, pending=False):
        return self.owner.batch(self.image,revision,self.image.tobytes(),now,activity_at,ack,pending)

    def test_explicit_version_activation_requires_a_new_jpeg_before_repair(self):
        self.jpeg();self.assertEqual(self.batch(),())
        self.assertFalse(self.owner.enable(2));self.assertEqual(self.batch(),())
        self.assertTrue(self.owner.enable(1));self.assertEqual(self.batch(),())
        self.jpeg();self.assertTrue(self.batch())
        self.assertFalse(self.owner.enable(0));self.assertTrue(self.batch())

    def test_exact_rgb565_network_bytes_and_source_sixteen_row_band_limit(self):
        colors=[(255,0,0),(0,255,0),(0,0,255),(255,255,255),(1,2,3),(123,45,67)]
        self.image.paste(Image.frombytes('RGB',(32,16),bytes(sum((list(colors[i%6]) for i in range(32*16)),[]))),(32,16))
        self.owner.enable(1);self.jpeg(((32,16,64,32),))
        parts=self.batch();self.assertEqual(len(parts),1);self.assertEqual(parts[0].box,(32,16,64,32))
        expected=bytes.fromhex('f80007e0001fffff00007968')
        raw=zlib.decompress(parts[0].payload)
        self.assertEqual(raw[:12],expected);self.assertEqual(len(raw),32*16*2)
        self.assertLessEqual(len(parts[0].payload),4057)

    def test_pending_jpeg_delayed_ack_and_recent_input_prevent_repair(self):
        self.owner.enable(1);self.jpeg()
        self.assertEqual(self.batch(now=.249),())
        self.assertEqual(self.batch(ack=False),());self.assertEqual(self.batch(pending=True),())
        self.assertEqual(self.batch(activity_at=.2),());self.assertTrue(self.batch(now=.451,activity_at=.2))

    def test_same_source_jpeg_refinement_does_not_restart_the_quiet_deadline(self):
        self.owner.enable(1);self.jpeg(now=0.)
        self.jpeg(now=.25)
        self.assertTrue(self.batch(now=.251))
        self.image.paste((0,0,255),(0,0,320,240));self.jpeg(now=.3)
        self.assertFalse(self.batch(now=.4));self.assertTrue(self.batch(now=.551))
        self.jpeg(revision=2,now=.6)
        self.assertFalse(self.batch(revision=2,now=.7));self.assertTrue(self.batch(revision=2,now=.851))

    def test_small_source_change_does_not_repeat_already_committed_repair_cells(self):
        self.image=Image.frombytes('RGB',(320,240),random.Random(42).randbytes(960)*240)
        self.owner.enable(1);self.jpeg()
        first=self.batch();self.assertTrue(first);self.assertLess(len(first),15)
        self.owner.commit(len(first),.3,.04)
        self.image.paste((0,255,0),(288,224,320,240));self.jpeg(((288,224,320,240),),now=.4)
        second=self.batch(now=.7);self.assertTrue(second)
        first_cells=covered_tiles([p.box for p in first]);second_cells=covered_tiles([p.box for p in second])
        self.assertFalse(first_cells&second_cells)

    def test_changed_pixels_and_geometry_do_not_reuse_prepared_packets(self):
        self.owner.enable(1);self.jpeg();self.assertTrue(self.batch())
        self.image.paste((0,0,255),(0,0,320,240));self.assertEqual(self.batch(),())
        self.jpeg(now=.4);self.assertEqual(self.batch(now=.5),())
        parts=self.batch(now=.7)
        self.assertTrue(all(zlib.decompress(p.payload)==b'\x00\x1f'*((p.box[2]-p.box[0])*(p.box[3]-p.box[1])) for p in parts))
        self.assertEqual(self.batch(revision=2),())
        self.jpeg(((0,0,32,16),),revision=2,now=.8)
        parts=self.batch(revision=2,now=1.1);self.assertEqual([p.box for p in parts],[(0,0,32,16)])

    def test_partial_repair_keeps_credit_pacing_and_every_batch_in_actual_wire_budget(self):
        self.image=Image.frombytes('RGB',(320,240),random.Random(42).randbytes(960)*240)
        self.owner.enable(1);self.jpeg();parts=self.batch();self.assertTrue(parts)
        self.assertLess(len(parts),15);self.assertLessEqual(19+sum(20+len(p.payload) for p in parts),4096)
        self.owner.commit(len(parts),.3,.2);self.assertEqual(self.batch(now=.499),())
        seen=list(parts);now=.5
        while parts:=self.batch(now=now):
            self.assertLessEqual(19+sum(20+len(p.payload) for p in parts),4096)
            seen.extend(parts);self.owner.commit(len(parts),now,.2);now+=.201
        self.assertEqual([p.box for p in seen],[(0,y,320,y+16) for y in range(0,240,16)])
        self.assertEqual(self.batch(now=10),())

    def test_noisy_or_whole_budget_refusal_produces_no_partial_repair(self):
        rng=random.Random(41);raw=bytearray(320*240*3)
        for top in range(0,160,16):raw[top*960:(top+2)*960]=rng.randbytes(1920)
        bounded=Image.frombytes('RGB',(320,240),bytes(raw))
        for image in (Image.frombytes('RGB',(320,240),random.Random(42).randbytes(320*240*3)),
                      bounded):
            self.owner=LosslessRepair();self.image=image;self.owner.enable(1);self.jpeg(wire_bytes=1)
            self.assertFalse(self.batch());self.assertFalse(self.batch(now=10))
        self.owner=LosslessRepair();self.owner.enable(1);self.jpeg(wire_bytes=4096)
        self.assertTrue(self.batch(),'Larger whole budget must admit the same individually bounded bands')

    def test_new_jpeg_discards_unsent_old_compressed_pixels_after_partial_repair(self):
        self.image=Image.frombytes('RGB',(320,240),random.Random(42).randbytes(960)*240)
        self.owner.enable(1);self.jpeg();parts=self.batch();self.owner.commit(len(parts),.3,.04)
        self.image.paste((0,255,0),(0,0,320,240));self.jpeg(now=.4)
        parts=self.batch(now=.7);self.assertEqual(len(parts),15)
        self.assertTrue(all(zlib.decompress(p.payload)==b'\x07\xe0'*(320*16) for p in parts))


if __name__=='__main__':unittest.main()

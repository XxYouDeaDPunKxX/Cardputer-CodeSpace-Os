import io
import random
import struct
import unittest
import zlib
from threading import Thread
from unittest.mock import patch
from PIL import Image,ImageDraw
from mss.screenshot import ScreenShot
from csos_host import protocol
from csos_host.images import covered_tiles
from csos_host.frame_flow import FrameFlow
from csos_host.video import VideoProducer, CaptureUnavailable
from csos_host.view import DesktopView,Monitor
from view_test import Input


class PanelCapture:
    def __init__(self):
        self.image=Image.new('RGB',(320,240),(180,180,180))
        self.failed=False

    def monitors(self):
        return (Monitor(0,0,320,240),)

    def grab(self, region):
        if self.failed: raise OSError('Controlled capture failure')
        box=(region['left'],region['top'],region['left']+region['width'],region['top']+region['height'])
        image=self.image.crop(box)
        return ScreenShot(bytearray(image.tobytes('raw','BGRX')),region)


class SourceVideoProducerTests(unittest.TestCase):
    def test_fast_without_lossless_negotiation_remains_jpeg_only(self):
        self.producer.set_quality(0);self.first();self.time=.3
        self.assertFalse(self.producer.step());self.assertEqual(self.emitted(),[])

    def test_media_spans_expose_capture_encode_send_and_actual_jpeg_settings(self):
        import csos_host.video as video
        capture=self.capture.grab;encode=video.encode_jpeg
        def delayed_capture(region):
            self.time+=.005;return capture(region)
        def delayed_encode(*args):
            self.time+=.007;return encode(*args)
        def delayed_send(data):
            self.time+=.003;self.send(data)
        self.capture.grab=delayed_capture
        self.producer=VideoProducer(self.context,self.view,self.frames,self.capture,self.input,delayed_send,
                                    clock=lambda:self.time,media_telemetry=True)
        with patch('csos_host.video.encode_jpeg',delayed_encode):self.first()
        row=self.producer.take_media()
        self.assertEqual(row['capture_us'],5000)
        self.assertGreaterEqual(row['encode_us'],7000)
        self.assertEqual(row['send_us'],3000*row['records'])
        self.assertEqual((row['quality_mask'],row['jpeg_q_min'],row['jpeg_q_max'],row['subsampling_mask']),(2,70,70,1))
        self.assertEqual(row['frames'],1);self.assertGreater(row['jpeg_bytes'],0)
        self.assertEqual(self.producer.take_media()['frames'],0)
        self.capture.image=Image.new('RGB',(320,240),(50,70,100))
        self.assertTrue(self.producer.step());self.emitted()
        row=self.producer.take_media()
        self.assertEqual((row['quality_mask'],row['jpeg_q_min'],row['subsampling_mask']),(2,40,4))

    def setUp(self):
        self.context=protocol.RecordContext(0x12345678,15)
        self.view=DesktopView(False,False); self.frames=FrameFlow(); self.addCleanup(self.frames.close)
        self.capture=PanelCapture(); self.input=Input(160,120)
        self.records=[]; self.time=0.
        self.producer=VideoProducer(self.context,self.view,self.frames,self.capture,self.input,self.send,clock=lambda:self.time)

    def send(self, data):
        self.records.append(data)

    def emitted(self, ack=True):
        result=[]
        for data in self.records:
            header=protocol.parse_record_header(data[:8],'host',self.context)
            protocol.validate_record(header,data[8:],'host',self.context)
            result.append((chr(header.kind),data[8:]))
            if header.kind==ord('F') and ack:
                self.assertTrue(self.frames.acknowledge(struct.unpack_from('<I',data,8)[0]))
        self.records.clear(); return result

    def first(self):
        self.assertIs(self.producer.step(),True,'Production capture must emit its first actual paired frame')
        return self.emitted()

    def test_first_complete_frame_uses_actual_jpeg_geometry_and_negotiated_flags(self):
        records=self.first(); self.assertEqual(records[-1][0],'F')
        self.assertTrue(all(kind=='T' for kind,_ in records[:-1]))
        boxes=[]
        for _,payload in records[:-1]:
            x,y,width,height,size=struct.unpack_from('<HHHHI',payload)
            self.assertEqual(size,len(payload)-12); self.assertLessEqual(size,8192)
            boxes.append((x,y,x+width,y+height))
            with Image.open(io.BytesIO(payload[12:])) as image:
                image.load(); self.assertEqual(image.size,(width,height))
        self.assertEqual(covered_tiles(boxes),{(x,y) for x in range(10) for y in range(15)})
        self.assertEqual(struct.unpack('<IHBBBBB',records[-1][1]),(1,100,0,1,1,1,28))
        self.assertEqual(self.frames.committed_frame,1); self.assertIsNotNone(self.frames.geometry(1))

    def test_quiet_capture_returns_credit_and_heartbeat_is_not_a_frame(self):
        self.first(); self.time=1.99
        self.assertIs(self.producer.step(),False); self.assertEqual(self.emitted(),[])
        self.time=2.01; self.assertIs(self.producer.step(),False)
        self.assertEqual(self.emitted(),[('H',b'')]); self.assertEqual(self.frames.committed_frame,1)
        self.time=2.02; self.assertIs(self.producer.step(),False); self.assertEqual(self.emitted(),[])
        self.view.refresh(); self.assertIs(self.producer.step(),True)
        self.assertEqual(struct.unpack_from('<I',self.emitted()[-1][1])[0],2)

    def test_quality_change_forces_full_refresh_and_invalid_quality_is_rejected(self):
        self.first(); self.producer.set_quality(2)
        self.assertIs(self.producer.step(),True)
        self.assertEqual(struct.unpack('<IHBBBBB',self.emitted()[-1][1])[4],2)
        for value in (-1,3,True,None):
            with self.assertRaises(ValueError): self.producer.set_quality(value)

    def test_motion_repairs_every_merged_painted_cell_after_source_quiet_delay(self):
        self.first(); self.time=.1
        draw=ImageDraw.Draw(self.capture.image)
        changed={(column,row) for row in range(15) for column in (0,9)} | {(column,0) for column in range(10)}
        changed |= {(column,14) for column in range(10)} #46 cells, broad motion with huge merged overdraw
        self.assertGreater(len(changed),45)
        for column,row in changed:
            draw.rectangle((column*32,row*16,column*32+31,row*16+15),fill=(255,0,0))
        self.assertIs(self.producer.step(),True); motion=self.emitted()
        painted=covered_tiles([(x,y,x+w,y+h) for kind,payload in motion if kind=='T'
                               for x,y,w,h in [struct.unpack_from('<HHHH',payload)]])
        self.assertTrue(changed<painted)
        self.time=.34; self.assertIs(self.producer.step(),False); self.assertEqual(self.emitted(),[])
        self.time=.351; self.assertIs(self.producer.step(),True); repair=self.emitted()
        repaired=covered_tiles([(x,y,x+w,y+h) for kind,payload in repair if kind=='T'
                                for x,y,w,h in [struct.unpack_from('<HHHH',payload)]])
        self.assertLessEqual(painted,repaired)
        self.time=.7; self.assertIs(self.producer.step(),False); self.assertEqual(self.emitted(),[])

    def test_early_native_ack_during_f_send_cannot_commit_a_failed_send(self):
        class FailAfterAck(Exception): pass
        def send(data):
            self.records.append(data)
            if data[0]==ord('F'):
                self.assertEqual(self.frames.committed_frame,0)
                self.assertTrue(self.frames.acknowledge(struct.unpack_from('<I',data,8)[0]))
                raise FailAfterAck()
        self.producer=VideoProducer(self.context,self.view,self.frames,self.capture,self.input,send,clock=lambda:self.time)
        with self.assertRaises(FailAfterAck): self.producer.step()
        self.assertEqual(self.frames.committed_frame,0); self.assertIsNone(self.frames.geometry(1))
        self.assertIsNone(self.producer.step())

    def test_capture_failure_returns_credit_but_tile_write_failure_closes_flow(self):
        self.capture.failed=True
        with self.assertRaises(CaptureUnavailable): self.producer.step()
        self.assertEqual(self.records,[]); self.assertEqual(self.frames.committed_frame,0)
        self.capture.failed=False
        self.assertIs(self.producer.step(),True)
        self.assertEqual(self.frames.committed_frame,1); self.emitted()
        frames=FrameFlow(); self.addCleanup(frames.close); self.capture.failed=False
        def fail(data): raise OSError('Controlled partial tile write')
        producer=VideoProducer(self.context,self.view,frames,self.capture,self.input,fail)
        with self.assertRaises(OSError): producer.step()
        self.assertEqual(frames.committed_frame,0); self.assertIsNone(frames.geometry(1))

    def test_failed_quiet_heartbeat_preserves_original_write_fault_and_closes_flow(self):
        def send(data):
            if data[0]==ord('H'): raise OSError('Controlled heartbeat write failure')
            self.records.append(data)
        self.producer=VideoProducer(self.context,self.view,self.frames,self.capture,self.input,send,clock=lambda:self.time)
        self.first(); self.time=2.01
        with self.assertRaisesRegex(OSError,'heartbeat write failure'): self.producer.step()
        self.assertEqual(self.frames.committed_frame,1); self.assertIsNone(self.frames.geometry(1))
        self.assertIsNone(self.producer.step())

    def test_only_implemented_negotiated_image_input_flags_are_emitted(self):
        basic=protocol.RecordContext(5,3); frames=FrameFlow(); self.addCleanup(frames.close)
        data=[]; producer=VideoProducer(basic,self.view,frames,self.capture,self.input,data.append)
        self.assertIs(producer.step(),True)
        self.assertEqual(struct.unpack('<IHBBBBB',data[-1][8:])[-1],4)
        for caps in (0,1,2,35,67):
            with self.assertRaises(ValueError):
                VideoProducer(protocol.RecordContext(6,caps),self.view,FrameFlow(),self.capture,self.input,data.append)

    def test_duplex_frame_flags_distinguish_owner_availability_from_actual_playback(self):
        context=protocol.RecordContext(7,35);frames=FrameFlow();self.addCleanup(frames.close)
        data=[];active=[False]
        producer=VideoProducer(context,self.view,frames,self.capture,self.input,data.append,
                               audio_active=lambda:active[0])
        self.assertIs(producer.step(),True)
        self.assertEqual(struct.unpack('<IHBBBBB',data[-1][8:])[-1],68)
        self.assertTrue(frames.acknowledge(1));active[0]=True;self.view.refresh()
        self.assertIs(producer.step(),True)
        self.assertEqual(struct.unpack('<IHBBBBB',data[-1][8:])[-1],70)


class SourceLosslessProducerTests(unittest.TestCase):
    emitted=SourceVideoProducerTests.emitted
    first=SourceVideoProducerTests.first

    def setUp(self):
        self.context=protocol.RecordContext(0x12345678,31)
        self.view=DesktopView(False,False);self.frames=FrameFlow();self.addCleanup(self.frames.close)
        self.capture=PanelCapture();self.input=Input(160,120)
        self.records=[];self.time=0.;self.fail_j=False
        self.producer=VideoProducer(self.context,self.view,self.frames,self.capture,self.input,self.send,clock=lambda:self.time)

    def send(self,data):
        if self.fail_j and data[0]==ord('J'):raise OSError('Controlled lossless send failure')
        self.records.append(data)

    def test_fast_motion_then_quiet_repairs_exact_pixels_after_ack_and_input_gates(self):
        self.capture.image=Image.new('RGB',(320,240),(22,33,51))
        self.capture.image.paste((24,24,24),(0,0,320,20))
        self.producer.set_quality(0);self.producer.activate_lossless(1)
        self.first();self.time=.1
        self.capture.image.paste((30,40,60),(0,20,320,240))
        self.assertTrue(self.producer.step());motion=self.emitted()
        self.assertTrue(all(k=='T' for k,_ in motion[:-1]))
        self.assertTrue(all(Image.open(io.BytesIO(p[12:])).layer[0][1:3]==(2,2) for _,p in motion[:-1]))
        self.time=.4;self.assertTrue(self.producer.step());self.emitted(ack=False)
        self.time=.7;self.assertFalse(self.producer.step());self.assertEqual(self.emitted(),[])
        self.assertTrue(self.frames.acknowledge(3));self.producer.note_input()
        self.time=.949;self.assertFalse(self.producer.step())
        self.time=.951;self.assertTrue(self.producer.step());repaired=self.emitted()
        self.assertTrue(all(k=='J' for k,_ in repaired[:-1]))
        self.assertLessEqual(sum(8+len(p) for _,p in repaired),4096)
        self.assertEqual(repaired[-1][1][8],0)
        pixels=bytearray(320*240*2);coverage=set()
        for kind,p in repaired[:-1]:
            x,y,w,h,size=struct.unpack_from('<HHHHI',p);self.assertEqual(size,len(p)-12)
            raw=zlib.decompress(p[12:]);self.assertEqual(len(raw),w*h*2)
            coverage|=covered_tiles(((x,y,x+w,y+h),))
            for row in range(h):pixels[((y+row)*320+x)*2:((y+row)*320+x+w)*2]=raw[row*w*2:(row+1)*w*2]
        expected=b''.join(struct.pack('>H',((r&248)<<8)|((g&252)<<3)|(b>>3))
                          for r,g,b in self.capture.image.get_flattened_data())
        self.assertEqual(len(coverage),150);self.assertEqual(bytes(pixels),expected)

    def test_refused_version_keeps_jpeg_then_changed_pixels_repair_after_explicit_activation(self):
        first=self.first();self.assertTrue(first[-1][1][-1]&32)
        self.assertFalse(self.producer.activate_lossless(2));self.time=.3
        self.assertFalse(self.producer.step());self.assertEqual(self.emitted(),[])
        self.assertTrue(self.producer.activate_lossless(1))
        self.assertTrue(self.producer.step());fresh=self.emitted()
        self.assertEqual(struct.unpack_from('<HHHH',fresh[0][1]),(0,0,320,240))
        ImageDraw.Draw(self.capture.image).rectangle((0,0,31,15),fill=(0,0,255))
        self.time=.4;self.assertTrue(self.producer.step());self.assertTrue(all(k=='T' for k,_ in self.emitted()[:-1]))
        self.time=.651;self.assertTrue(self.producer.step());parts=self.emitted()
        self.assertTrue(all(k=='J' for k,_ in parts[:-1]))
        first=zlib.decompress(parts[0][1][12:]);self.assertEqual(first[:64],b'\x00\x1f'*32)
        self.assertEqual(struct.unpack_from('<I',parts[-1][1])[0],4)

    def test_ack_and_recent_input_gate_repair_without_losing_frame_credit(self):
        self.producer.activate_lossless(1);self.producer.step();self.emitted(ack=False)
        self.assertFalse(self.frames.fully_acknowledged)
        self.time=.3;self.assertFalse(self.producer.step());self.assertEqual(self.emitted(),[])
        self.assertTrue(self.frames.acknowledge(1));self.assertTrue(self.frames.fully_acknowledged)
        self.time=.4;self.producer.note_input();self.time=.649;self.assertFalse(self.producer.step())
        self.time=.651;self.assertTrue(self.producer.step());parts=self.emitted()
        self.assertTrue(all(k=='J' for k,_ in parts[:-1]));self.assertLessEqual(sum(8+len(p) for _,p in parts),4096)
        self.assertTrue(self.frames.fully_acknowledged)

    def test_early_ack_is_not_complete_credit_until_actual_f_commit(self):
        def send(data):
            self.records.append(data)
            if data[0]==ord('F'):
                self.assertTrue(self.frames.acknowledge(struct.unpack_from('<I',data,8)[0]))
                self.assertFalse(self.frames.fully_acknowledged)
        self.producer=VideoProducer(self.context,self.view,self.frames,self.capture,self.input,send,clock=lambda:self.time)
        self.assertTrue(self.producer.step());self.assertTrue(self.frames.fully_acknowledged)

    def test_y_arriving_during_f_send_cannot_retroactively_mark_earlier_jpeg(self):
        def send(data):
            self.records.append(data)
            if data[0]==ord('F') and struct.unpack_from('<I',data,8)[0]==1:
                self.producer.activate_lossless(1)
        self.producer=VideoProducer(self.context,self.view,self.frames,self.capture,self.input,send,clock=lambda:self.time)
        self.first();self.time=.3
        self.assertTrue(self.producer.step());self.assertTrue(all(k=='T' for k,_ in self.emitted()[:-1]))
        self.time=.551;self.assertTrue(self.producer.step());self.assertEqual(self.emitted()[0][0],'J')

    def test_fast_activation_after_first_frame_refreshes_once_then_repairs_stationary_desktop(self):
        self.producer.set_quality(0);self.first();self.time=.3
        self.assertTrue(self.producer.activate_lossless(1))
        self.assertTrue(self.producer.step());fresh=self.emitted()
        self.assertTrue(all(k=='T' for k,_ in fresh[:-1]))
        self.assertEqual(struct.unpack_from('<HHHH',fresh[0][1]),(0,0,320,240))
        self.time=.551;self.assertTrue(self.producer.step());repair=self.emitted()
        self.assertEqual(len([k for k,_ in repair if k=='J']),15)
        self.assertTrue(self.producer.activate_lossless(1));self.time=.9
        self.assertFalse(self.producer.step());self.assertEqual(self.emitted(),[])

    def test_input_during_compression_is_not_blocked_and_invalidates_unsent_batch(self):
        self.producer.activate_lossless(1);self.first();self.time=.3;compress=zlib.compress;fired=[]
        def interactive(data,level):
            if not fired:
                fired.append(True);thread=Thread(target=self.producer.note_input);thread.start();thread.join(.5)
                self.assertFalse(thread.is_alive(),'Compression cannot hold the input/state lock')
            return compress(data,level=level)
        with patch('csos_host.lossless.zlib.compress',interactive):self.assertFalse(self.producer.step())
        self.assertTrue(fired);self.assertEqual(self.emitted(),[]);self.assertEqual(self.frames.committed_frame,1)
        self.time=.551;self.assertTrue(self.producer.step());self.assertEqual(self.emitted()[-1][0],'F')

    def test_lossless_send_failure_cannot_commit_f_or_reuse_failed_flow(self):
        self.producer.activate_lossless(1);self.first();self.time=.3;self.fail_j=True
        with self.assertRaisesRegex(OSError,'lossless send failure'):self.producer.step()
        self.assertEqual(self.frames.committed_frame,1);self.assertIsNone(self.frames.geometry(1))
        self.assertIsNone(self.producer.step());self.assertEqual(self.records,[])

    def test_low_quality_jpeg_is_repaired_before_the_same_coverage_goes_lossless(self):
        self.producer.activate_lossless(1);self.first();self.time=.1
        draw=ImageDraw.Draw(self.capture.image)
        for column,row in ({(c,r) for r in range(15) for c in (0,9)}|{(c,r) for c in range(10) for r in (0,14)}):
            draw.rectangle((column*32,row*16,column*32+31,row*16+15),fill=(255,0,0))
        self.assertTrue(self.producer.step());self.emitted();self.time=.351
        self.assertTrue(self.producer.step());sharp=self.emitted();self.assertTrue(all(k=='T' for k,_ in sharp[:-1]))
        self.time=.352
        self.assertTrue(self.producer.step());repaired=self.emitted();self.assertTrue(all(k=='J' for k,_ in repaired[:-1]))
        cover=covered_tiles([(x,y,x+w,y+h) for k,p in repaired if k=='J' for x,y,w,h in [struct.unpack_from('<HHHH',p)]])
        self.assertEqual(len(cover),150)


class SourceRegionalProducerTests(unittest.TestCase):
    first=SourceVideoProducerTests.first

    def setUp(self):
        self.context=protocol.RecordContext(0x12345678,31)
        self.view=DesktopView(False,False);self.frames=FrameFlow();self.addCleanup(self.frames.close)
        self.capture=PanelCapture();self.input=Input(160,120);self.records=[];self.time=100.
        self.producer=VideoProducer(self.context,self.view,self.frames,self.capture,self.input,self.records.append,
                                    clock=lambda:self.time,regional=True)

    def emitted(self,ack=True):
        records=SourceVideoProducerTests.emitted(self,ack)
        if ack:self.producer.acknowledged()
        return records

    def change(self, value, static=False):
        ImageDraw.Draw(self.capture.image).rectangle((0,0,159,63),fill=(value,70,100))
        if static:ImageDraw.Draw(self.capture.image).rectangle((224,128,287,143),fill=(value,value,value))

    def test_fast_regional_idle_uses_the_same_negotiated_lossless_owner(self):
        self.producer.set_quality(0);self.producer.activate_lossless(1)
        self.first();self.time=100.3
        self.assertTrue(self.producer.step());records=self.emitted()
        self.assertTrue(all(k=='J' for k,_ in records[:-1]))
        self.assertEqual(records[-1][1][8],0)
        self.assertEqual(sum(len(zlib.decompress(p[12:])) for k,p in records if k=='J'),320*240*2)

    def test_static_area_recovers_during_local_motion_and_source_phase_counts_follow_ack(self):
        baseline=self.first();high=Image.open(io.BytesIO(baseline[0][1][12:])).quantization
        for at,value,static in ((100.1,50,True),(100.2,90,True),(100.3,130,False)):
            self.time=at;self.change(value,static);self.assertTrue(self.producer.step());self.emitted()
        self.time=100.5;self.change(170);self.assertTrue(self.producer.step());records=self.emitted()
        static=[];motion=[]
        for kind,payload in records:
            if kind!='T':continue
            x,y,w,h=struct.unpack_from('<HHHH',payload);quant=Image.open(io.BytesIO(payload[12:])).quantization
            if x<=224<x+w and y<=128<y+h:static.append(quant)
            if x==0 and y==0:motion.append(quant)
        self.assertIn(high,static);self.assertTrue(any(quant!=high for quant in motion))
        snapshot=self.producer.region_metrics
        self.assertGreater(snapshot['counts']['completed']['jpeg_refine'],0)
        self.assertEqual(snapshot['counts']['sent'],snapshot['counts']['completed'])

    def test_noisy_regional_repairs_respect_actual_wire_budget_and_eventually_recover_every_cell(self):
        self.first();self.time=100.1
        self.capture.image=Image.frombytes('RGB',(320,240),random.Random(42).randbytes(320*240*3))
        self.assertTrue(self.producer.step());self.emitted();repaired=set();batches=0
        for i in range(40):
            self.time=100.4+i*.3
            if not self.producer.step():break
            records=self.emitted();parts=[p for k,p in records if k=='T'];self.assertTrue(parts)
            self.assertLessEqual(sum(8+len(p) for p in parts),4096)
            repaired|=covered_tiles([(x,y,x+w,y+h) for p in parts for x,y,w,h in [struct.unpack_from('<HHHH',p)]])
            batches+=1
        self.assertGreater(batches,1);self.assertEqual(len(repaired),150)
        self.assertEqual(self.producer.region_metrics['low_quality_cells'],0)

    def test_early_ack_on_failed_f_cannot_advance_regional_sent_or_completed_counts(self):
        def send(data):
            self.records.append(data)
            if data[0]==ord('F'):
                self.assertTrue(self.frames.acknowledge(struct.unpack_from('<I',data,8)[0]))
                self.producer.acknowledged();raise OSError('Controlled regional F failure')
        self.producer=VideoProducer(self.context,self.view,self.frames,self.capture,self.input,send,
                                    clock=lambda:self.time,regional=True)
        with self.assertRaisesRegex(OSError,'regional F failure'):self.producer.step()
        snapshot=self.producer.region_metrics
        self.assertEqual(snapshot['batches'],{'sent':0,'completed':0})
        self.assertEqual(snapshot['pending_frames'],());self.assertEqual(self.frames.committed_frame,0)

    def test_regional_lossless_waits_for_jpeg_sharp_then_counts_actual_completed_repair(self):
        self.producer.activate_lossless(1);self.first()
        for at,value in ((100.1,50),(100.2,90)):
            self.time=at;self.change(value);self.producer.step();self.emitted()
        kinds=[]
        for i in range(10):
            self.time=100.5+i*.3
            if self.producer.step():kinds.append([k for k,_ in self.emitted()])
            if self.producer.region_metrics['counts']['completed']['lossless']:break
        self.assertTrue(kinds and kinds[-1][0]=='J')
        self.assertTrue(all('J' not in frame for frame in kinds[:-1]))
        self.assertEqual(self.producer.region_metrics['counts']['completed']['lossless'],1)


if __name__=='__main__':
    unittest.main()

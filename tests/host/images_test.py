import io
import random
import unittest
from PIL import Image
from csos_host.images import ImageEncodingError, covered_tiles, dirty_tiles, encode_jpeg, regions_for_tiles


class PanelImageTests(unittest.TestCase):
    def test_exact_rgb_grid_initial_unchanged_and_single_pixel(self):
        original = bytes(320*240*3)
        self.assertEqual(dirty_tiles(None,original),{(x,y) for y in range(15) for x in range(10)})
        self.assertEqual(dirty_tiles(original,original),set())
        changed = bytearray(original); changed[(17*320+35)*3]=255
        self.assertEqual(dirty_tiles(original,bytes(changed)),{(1,1)})

    def test_merged_overdraw_coverage_is_distinct_from_changed_cells(self):
        changed = {(0,0),(2,0),(1,1),(4,4)}
        boxes = regions_for_tiles(changed)
        self.assertEqual(boxes,[(0,0,96,32),(128,64,160,80)])
        painted = covered_tiles(boxes)
        self.assertEqual(painted,{(x,y) for y in (0,1) for x in range(3)} | {(4,4)})
        self.assertTrue(changed < painted)
        self.assertEqual(regions_for_tiles(set()),[])

    def test_actual_baseline_jpeg_payload_and_declared_geometry(self):
        image = Image.new("RGB",(320,240),(0,255,0))
        parts = encode_jpeg(image,(32,16,96,48),70,0)
        self.assertEqual(len(parts),1)
        part = parts[0]
        self.assertEqual((part.box,part.quality,part.subsampling),((32,16,96,48),70,0))
        self.assertLessEqual(len(part.payload),8192)
        with Image.open(io.BytesIO(part.payload)) as decoded:
            decoded.load()
            self.assertEqual((decoded.format,decoded.size,decoded.mode),("JPEG",(64,32),"RGB"))
            self.assertFalse(decoded.info.get("progressive",False))
            r,g,b = decoded.getpixel((20,20))
            self.assertLessEqual(r,3); self.assertGreaterEqual(g,252); self.assertLessEqual(b,3)

    def test_noisy_frame_splits_with_exact_coverage_and_real_decodable_payloads(self):
        image = Image.frombytes("RGB",(320,240),random.Random(42).randbytes(320*240*3))
        parts = encode_jpeg(image,(0,0,320,240),88,0)
        self.assertGreater(len(parts),1)
        coverage = bytearray(320*240)
        for part in parts:
            left,top,right,bottom = part.box
            self.assertLessEqual(len(part.payload),8192)
            with Image.open(io.BytesIO(part.payload)) as decoded:
                decoded.load(); self.assertEqual(decoded.size,(right-left,bottom-top))
            for y in range(top,bottom):
                for x in range(left,right):
                    coverage[y*320+x] += 1
        self.assertEqual(coverage,bytes([1])*(320*240))

    def test_minimum_grid_cell_fallback_keeps_actual_quality_and_irreducible_error(self):
        image = Image.frombytes("RGB",(320,240),random.Random(8).randbytes(320*240*3))
        parts = encode_jpeg(image,(0,0,32,16),88,0,900)
        self.assertEqual(len(parts),1)
        self.assertLess(parts[0].quality,88); self.assertEqual(parts[0].subsampling,2)
        self.assertLessEqual(len(parts[0].payload),900)
        with self.assertRaises(ImageEncodingError):
            encode_jpeg(image,(0,0,32,16),88,0,1)

    def test_malformed_rgb_and_grid_never_become_a_change_plan(self):
        good = bytes(320*240*3)
        for previous,current in ((b"",good),(None,b""),(good,"invalid"),(good,good[:-1])):
            with self.subTest(previous=type(previous),current=type(current)), self.assertRaises(ValueError):
                dirty_tiles(previous,current)
        for tiles in ({(10,0)},{(0,15)},{(-1,0)},{(0,)},{("1",0)}):
            with self.subTest(tiles=tiles), self.assertRaises(ValueError):
                regions_for_tiles(tiles)

    def test_invalid_mode_size_box_settings_and_limits_fail_before_output(self):
        image = Image.new("RGB",(320,240))
        for box in ((0,0,0,16),(-32,0,32,16),(0,0,321,240),(0,0,33,16),(0,0,32,17)):
            with self.subTest(box=box), self.assertRaises(ValueError):
                encode_jpeg(image,box,70,0)
        for quality,subsampling,limit in ((-1,0,8192),(101,0,8192),(70,-1,8192),(70,3,8192),(70,0,0),(70,0,8193)):
            with self.subTest(quality=quality,subsampling=subsampling,limit=limit), self.assertRaises(ValueError):
                encode_jpeg(image,(0,0,32,16),quality,subsampling,limit)
        for bad in (Image.new("L",(320,240)),Image.new("RGB",(319,240))):
            with self.assertRaises(ValueError):
                encode_jpeg(bad,(0,0,32,16),70,0)


if __name__ == "__main__":
    unittest.main()

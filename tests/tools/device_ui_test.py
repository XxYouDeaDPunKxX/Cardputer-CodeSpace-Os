import io
import sys
from pathlib import Path
import unittest
ROOT=Path(__file__).resolve().parents[2]
sys.path.insert(0,str(ROOT/'tools'))
import test_device_ui as device_ui

class Port:
    def __init__(self,lines):self.lines=list(lines);self.sent=[]
    def write(self,data):self.sent.append(data);return len(data)
    def readline(self):return self.lines.pop(0) if self.lines else b''

class DeviceUiTests(unittest.TestCase):
    def row(self,n=1,image='ab00000000000000',ok=1):
        return f'T1 n={n} ok={ok} type=2 page=7 item=0 part=5 rev=9 stack=777 free=12345 min=11111 largest=10000 image={image}\n'.encode()
    def device(self,lines):return device_ui.Device(Port(lines),io.BytesIO(),io.StringIO(),'ab00000000000000')
    def test_numeric_observation_ignores_regular_logs_and_checks_build(self):
        device=self.device([b'I csos startup\n',self.row()]);row=device.request()
        self.assertEqual(row['page'],7);self.assertEqual(device.port.sent,[b'T1 1 0 0\n'])
    def test_crash_refusal_and_wrong_build_fail(self):
        for line in (b'***ERROR*** A stack overflow in task main has been detected.\n',
                     b'Guru Meditation Error\n',self.row(image='0000000000000000'),self.row(ok=0)):
            with self.subTest(line=line),self.assertRaises(device_ui.DeviceFailure):self.device([line]).request()
    def test_second_boot_is_not_mistaken_for_a_passing_test(self):
        device=self.device([self.row(),b'ESP-ROM:esp32s3-20210327\n',self.row(n=2)])
        device.request()
        with self.assertRaises(device_ui.DeviceFailure):device.request()
    def test_bad_rows_do_not_pass(self):
        for line in (b'T1 n=1 ok=1\n',self.row().replace(b'stack=777',b'stack=-1')):
            with self.subTest(line=line),self.assertRaises(device_ui.DeviceFailure):self.device([line]).request()
    def test_fragmented_serial_lines_are_reassembled(self):
        row=self.row();self.assertEqual(self.device([row[:12],row[12:]]).request()['rev'],9)
    def test_exhausted_stack_is_a_failure_with_retained_observation(self):
        device=self.device([self.row().replace(b'stack=777',b'stack=0')])
        with self.assertRaisesRegex(device_ui.DeviceFailure,'stack watermark reached zero'):device.request()
        self.assertEqual(device.minimum_stack,0)
        self.assertEqual(device.last['stack'],0)
if __name__=='__main__':unittest.main()

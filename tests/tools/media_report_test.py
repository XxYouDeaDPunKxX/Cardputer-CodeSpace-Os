import importlib.util
from pathlib import Path
import unittest


class MediaReportTests(unittest.TestCase):
    def setUp(self):
        path=Path(__file__).resolve().parents[2]/'tools/media_report.py'
        spec=importlib.util.spec_from_file_location('media_report',path)
        self.module=importlib.util.module_from_spec(spec);spec.loader.exec_module(self.module)

    def batch(self, sequence=1, start=0, end=3001000, run=1, drops=0, mask=2):
        return [f'[{tag}] f_quality_mask={mask} run={run} batch={sequence} row={i} start_us={start} end_us={end} cut_us=2 drops={drops}\n'
                for i,tag in enumerate(('MEDIA','VIDEO','AUDIO','PLAYBACK'),1)]

    def test_complete_ordered_batch_preserves_observations_without_cpu_subtraction(self):
        rows=self.module.read_batches(self.batch())
        self.assertTrue(rows[0]['complete']);self.assertTrue(rows[0]['usable'])
        self.assertEqual(rows[0]['rows']['VIDEO']['f_quality_mask'],2)
        self.assertNotIn('decoder_cpu_us',rows[0])

    def test_missing_reordered_duplicate_and_refused_rows_are_not_zero(self):
        original=self.batch()
        for lines in (original[:2]+original[3:],original[::-1],original[:2]+original[1:],self.batch(drops=1)):
            with self.subTest(lines=lines):
                result=self.module.read_batches(lines)
                self.assertFalse(result[0]['usable']);self.assertTrue(result[0]['issues'])

    def test_gap_mixed_quality_reset_and_microsecond_wrap_are_distinct(self):
        first=self.batch(start=0xffffff00,end=0x100000300)
        second=self.batch(sequence=3,start=0x100000300,end=0x100300300,mask=3)
        rows=self.module.read_batches(first+second+self.batch(run=2))
        self.assertTrue(rows[0]['usable']) # 64-bit time preserves the MCU32 wrap.
        self.assertIn('batch-gap',rows[1]['issues']);self.assertIn('mixed-quality',rows[1]['issues'])
        self.assertIn('session-reset',rows[2]['issues'])

    def test_clock_or_cumulative_counter_regression_invalidates_the_window(self):
        first=self.batch(drops=5)
        second=self.batch(sequence=2,start=1,end=2,drops=0)
        row=self.module.read_batches(first+second)[1]
        self.assertIn('clock-discontinuity',row['issues']);self.assertIn('drop-counter-reset',row['issues'])

    def test_persistence_transition_is_kept_out_of_steady_media_windows(self):
        lines=self.batch();lines[0]=lines[0].replace(' run=',' saves=1 save_us=125000 run=')
        row=self.module.read_batches(lines)[0]
        self.assertFalse(row['usable']);self.assertIn('settings-transition',row['issues'])

    def test_phase_requires_confirmed_pair_controls_and_active_microphone(self):
        device=dict(usable=True,rows={'VIDEO':dict(session=7,frame=10,f_quality_mask=2),
                    'PLAYBACK':dict(negotiated=1,playback=1),'AUDIO':dict(mic=1,host=1),
                    'MEDIA':dict(wanted=1,error=0)})
        host=dict(session=7,acked_frame=10,q_applied=1,cap_applied=0,video_quality_mask=2,
                  final=False,failure=None,observer_drops=0,audio=dict(negotiated=True,playback=True,
                  wanted=True,pcm_ready=True,active=True))
        self.assertEqual(self.module.phase_issues(device,host,quality=1,playback=True,microphone=True),[])
        host['q_applied']=2
        self.assertIn('host-quality',self.module.phase_issues(device,host,quality=1,playback=True,microphone=True))
        host['q_applied']=1;host['session']=8
        self.assertIn('session-mismatch',self.module.phase_issues(device,host,quality=1,playback=True,microphone=True))
        host['session']=7;host['audio']['pcm_ready']=False
        self.assertIn('microphone-unconfirmed',self.module.phase_issues(device,host,quality=1,playback=True,microphone=True))

    def test_absent_phase_data_is_unknown_instead_of_matching_an_off_control(self):
        self.assertTrue(self.module.phase_issues({}, {},quality=1,playback=False,microphone=False))


if __name__=='__main__':unittest.main()

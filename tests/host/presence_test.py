"""Source authenticated-P lease files, replacement ownership and failure expiry."""
import json
import math
import os
from pathlib import Path
import tempfile
import subprocess
import unittest
from unittest.mock import patch

from csos_host import presence


class PresenceTests(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.path = Path(temporary.name) / 'lease.json'
        self.now = 100.0
        self.metadata = patch.object(presence, '_process_start', return_value='12345')
        self.metadata.start()
        self.addCleanup(self.metadata.stop)

    def lease(self):
        return presence.Lease(self.path, clock=lambda: self.now)

    def test_only_renewal_publishes_private_record_and_close_revokes_it(self):
        lease = self.lease()
        self.assertFalse(self.path.exists())
        self.assertTrue(lease())
        first = json.loads(self.path.read_text())
        self.assertEqual(set(first), {'at', 'pid', 'owner', 'source_start'})
        self.assertEqual((first['at'], first['pid'], first['source_start']), (100., os.getpid(), '12345'))
        self.assertTrue(first['owner'])
        if os.name == 'posix':
            self.assertEqual(self.path.stat().st_mode & 0o777, 0o600)
        self.now = 102.
        self.assertTrue(lease())
        self.assertEqual(json.loads(self.path.read_text()), {**first, 'at': 102.})
        lease.close()
        self.assertFalse(self.path.exists())
        self.assertFalse(lease())
        self.assertFalse(self.path.exists())

    def test_old_close_or_late_renewal_cannot_remove_or_replace_new_owner(self):
        old, new = self.lease(), self.lease()
        self.assertTrue(old())
        first = self.path.read_text()
        self.assertTrue(new())
        replacement = self.path.read_text()
        self.assertNotEqual(first, replacement)
        old.close()
        self.assertFalse(old())
        self.assertEqual(self.path.read_text(), replacement)
        new.close()
        self.assertFalse(self.path.exists())

    def test_invalid_clock_or_missing_process_identity_does_not_publish(self):
        for value in (math.nan, math.inf, -math.inf, -1.):
            self.now = value
            self.assertFalse(self.lease()())
            self.assertFalse(self.path.exists())
        self.now = 100.
        with patch.object(presence, '_process_start', return_value=None):
            self.assertFalse(self.lease()())
        self.assertFalse(self.path.exists())

    def test_atomic_publish_failure_keeps_previous_owner_and_no_temporary_record(self):
        old, candidate = self.lease(), self.lease()
        self.assertTrue(old())
        original = self.path.read_bytes()
        with patch.object(presence.os, 'replace', side_effect=OSError('fixture write refusal')):
            self.assertFalse(candidate())
        self.assertEqual(self.path.read_bytes(), original)
        self.assertEqual([path.name for path in self.path.parent.iterdir()], ['lease.json'])
        self.assertTrue(candidate())
        old.close()
        self.assertTrue(self.path.exists())
        candidate.close()

    def test_unlink_failure_still_disables_future_renewal_and_close_can_retry(self):
        lease = self.lease()
        lease()
        original = self.path.read_bytes()
        with patch.object(Path, 'unlink', side_effect=PermissionError('fixture unlink refusal')):
            lease.close()
        self.now = 104.
        self.assertFalse(lease())
        self.assertEqual(self.path.read_bytes(), original)
        lease.close()
        self.assertFalse(self.path.exists())

    def test_corrupt_or_other_process_record_is_preserved_by_close(self):
        lease = self.lease()
        lease()
        record = json.loads(self.path.read_text())
        for data in ('operator bytes', json.dumps({**record, 'pid': os.getpid() + 1})):
            self.path.write_text(data)
            lease.close()
            self.assertEqual(self.path.read_text(), data)

    @unittest.skipUnless(os.name == 'posix', 'Actual Linux /proc process identity and Node consumer')
    def test_actual_process_record_is_accepted_by_independent_node_consumer_then_revoked(self):
        self.metadata.stop()
        lease = presence.Lease(self.path)
        self.assertTrue(lease())
        module = Path(__file__).resolve().parents[2] / 'host/presence_rpc.cjs'
        script = "const {leaseActive}=require(process.argv[1]); console.log(leaseActive(process.argv[2]));"
        def active():
            return subprocess.check_output(['node', '-e', script, str(module), str(self.path)],
                                           text=True, timeout=5).strip()
        self.assertEqual(active(), 'true')
        lease.close()
        self.assertEqual(active(), 'false')


if __name__ == '__main__':
    unittest.main()

"""Source managed profile behavior; the external xfconf CLI is the I/O seam."""
import json
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest
from unittest.mock import patch

from csos_host import desktop_profile as profile


class DesktopProfileTests(unittest.TestCase):
    def setUp(self):
        self.temporary=tempfile.TemporaryDirectory();self.addCleanup(self.temporary.cleanup)
        base=Path(self.temporary.name);self.home=base/'home';self.config=base/'config';self.assets=base/'assets'
        shutil.copytree(Path(__file__).parents[2]/'desktop',self.assets)
        self.commands=[]
        def xfconf(command,*,check):
            self.assertTrue(check);self.assertEqual(command[0],'xfconf-query')
            self.commands.append(command);return subprocess.CompletedProcess(command,0)
        seam=patch.object(profile.subprocess,'run',side_effect=xfconf)
        self.xfconf=seam.start();self.addCleanup(seam.stop)
        self.marker=self.config/'cardputer-codespace-os/desktop-profile.json'
        self.pending=self.config/'cardputer-codespace-os/desktop-profile-pending.json'
        if os.name=='nt':
            # Windows denied this Linux-only symlink with WinError1314. Keep
            # profile/file checks; actual GTK2 link remains Linux qualification.
            links=patch.object(Path,'symlink_to')
            links.start();self.addCleanup(links.stop)

    def apply(self,restore=False):return profile.apply(self.assets,self.home,self.config,restore=restore)

    def test_first_apply_uses_source_properties_assets_and_english_commands(self):
        self.assertTrue(self.apply())
        self.assertIn(['xfconf-query','-c','xsettings','-p','/Xft/DPI','--create','-t','int','-s','120'],self.commands)
        self.assertIn(['xfconf-query','-c','xfwm4','-p','/general/use_compositing','--create','-t','bool','-s','false'],self.commands)
        array=next(c for c in self.commands if '/panels' in c)
        self.assertIn('--force-array',array)
        css=(self.home/'.themes/CSOS-Greybird/gtk-3.0/gtk.css').read_text()
        self.assertIn("/usr/share/themes/Greybird/gtk-3.0/gtk.css",css)
        self.assertIn('min-width: 12px',css);self.assertIn('min-height: 26px',css)
        if os.name=='posix':
            gtk2=self.home/'.themes/CSOS-Greybird/gtk-2.0'
            self.assertTrue(gtk2.is_symlink())
            self.assertEqual(os.readlink(gtk2),'/usr/share/themes/Greybird/gtk-2.0')
        launcher=(self.config/'xfce4/panel/launcher-102/terminal.desktop').read_text()
        self.assertIn('Name=Terminal\n',launcher)
        self.assertIn('Exec=exo-open --launch TerminalEmulator\n',launcher)
        finder=(self.config/'xfce4/panel/launcher-102/appfinder.desktop').read_text()
        self.assertIn('Name=Application Finder\n',finder);self.assertIn('Exec=xfce4-appfinder\n',finder)
        self.assertEqual((self.config/'cardputer-codespace-os/gtk-overlay-scrolling').read_text(),'0\n')
        self.assertTrue(self.marker.is_file());self.assertFalse(self.pending.exists())

    def test_ordinary_start_preserves_operator_values_and_needs_no_asset_reapplication(self):
        self.apply();self.commands.clear()
        css=self.home/'.themes/CSOS-Greybird/gtk-3.0/gtk.css';css.write_text('operator CSS')
        launcher=self.config/'xfce4/panel/launcher-102/terminal.desktop';launcher.write_text('operator launcher')
        shutil.rmtree(self.assets)
        self.assertFalse(self.apply())
        self.assertEqual(self.commands,[])
        self.assertEqual(css.read_text(),'operator CSS');self.assertEqual(launcher.read_text(),'operator launcher')

    def test_explicit_restore_updates_managed_values_only(self):
        self.apply();self.commands.clear()
        unrelated=self.config/'custom-application';unrelated.write_text('operator data')
        css=self.home/'.themes/CSOS-Greybird/gtk-3.0/gtk.css';css.write_text('operator CSS')
        self.assertTrue(self.apply(restore=True))
        self.assertNotEqual(css.read_text(),'operator CSS')
        self.assertEqual(unrelated.read_text(),'operator data')
        self.assertTrue(self.commands);self.assertFalse(self.pending.exists())

    def test_failed_initial_application_never_claims_initialized_and_can_retry(self):
        self.xfconf.side_effect=subprocess.CalledProcessError(1,['xfconf-query'])
        with self.assertRaises(subprocess.CalledProcessError):self.apply()
        self.assertFalse(self.marker.exists());self.assertTrue(self.pending.exists())
        self.xfconf.side_effect=None
        self.assertTrue(self.apply())
        self.assertTrue(self.marker.exists());self.assertFalse(self.pending.exists())

    def test_failed_restore_cannot_be_hidden_by_the_previous_initialized_marker(self):
        self.apply();before=self.marker.read_bytes()
        self.xfconf.side_effect=subprocess.CalledProcessError(1,['xfconf-query'])
        with self.assertRaises(subprocess.CalledProcessError):self.apply(restore=True)
        self.assertEqual(self.marker.read_bytes(),before);self.assertTrue(self.pending.exists())
        with self.assertRaises(RuntimeError):self.apply()
        self.xfconf.side_effect=None
        self.assertTrue(self.apply(restore=True));self.assertFalse(self.pending.exists())

    def test_incompatible_assets_do_not_mutate_configuration(self):
        path=self.assets/'profile.json';data=json.loads(path.read_text());data['version']=True
        path.write_text(json.dumps(data))
        with self.assertRaises(ValueError):self.apply()
        self.assertEqual(self.commands,[]);self.assertFalse(self.config.exists())
        self.assertFalse(self.home.exists())

    def test_corrupt_initialized_marker_does_not_trigger_silent_reset(self):
        self.apply();self.marker.write_text('old unversioned marker');self.commands.clear()
        with self.assertRaises(ValueError):self.apply()
        self.assertEqual(self.commands,[])
        self.assertTrue(self.apply(restore=True))


if __name__=='__main__':unittest.main()

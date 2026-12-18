"""Source provisioning behavior through real files and actual role consumers."""
import contextlib
import io
import json
import os
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

from csos_host import provision
from csos_host.bridge import load_config as bridge_config
from csos_host.server import load_config as desktop_config


class ProvisionTests(unittest.TestCase):
    def setUp(self):
        self.temporary=tempfile.TemporaryDirectory()
        self.addCleanup(self.temporary.cleanup)
        self.root=Path(self.temporary.name)/'new-state'
        self.env={'CSOS_BRIDGE_USER':'fixture-user','CSOS_BRIDGE_PASSWORD':'fixture-basic',
                  'CSOS_CXL_PIN':'fixture-pin','CSOS_GH_TOKEN':'fixture-management',
                  'CSOS_GH_TOKEN_EXPIRES':'2026-12-02','CODESPACE_NAME':'fixture-space'}

    def snapshots(self):
        return {p.name:p.read_bytes() for p in self.root.iterdir() if p.is_file()}

    def test_missing_one_source_secret_publishes_nothing(self):
        for key in ('CSOS_BRIDGE_USER','CSOS_BRIDGE_PASSWORD','CSOS_CXL_PIN','CSOS_GH_TOKEN'):
            env=dict(self.env);del env[key]
            with self.subTest(key=key):
                self.assertFalse(provision.provision(self.root,env))
                self.assertFalse(self.root.exists())
        with self.assertRaises(FileNotFoundError):provision.load_state(self.root)

    def test_fresh_roles_are_consumed_by_actual_new_pair_loaders(self):
        self.assertTrue(provision.provision(self.root,self.env))
        self.assertEqual(set(self.snapshots()),{'bridge.json','desktop.json','github.json','exposure.json'})
        self.assertEqual(bridge_config(self.root/'bridge.json').password,'fixture-basic')
        self.assertEqual(desktop_config(self.root/'desktop.json').desktop_pin,'fixture-pin')
        self.assertEqual(desktop_config(self.root/'desktop.json').display,':77')
        state=provision.load_state(self.root)
        self.assertEqual(state.github_token,'fixture-management')
        self.assertFalse(state.exposure['enabled'])
        self.assertEqual(state.exposure['token_expires'],'2026-12-02')
        self.assertNotIn('fixture-',repr(state))

    def test_policy_remains_readable_for_pause_when_another_role_is_invalid(self):
        provision.provision(self.root,self.env)
        policy=(self.root/'exposure.json').read_bytes()
        (self.root/'github.json').write_text('invalid operator credential record')
        with self.assertRaises(ValueError):
            provision.load_state(self.root)
        self.assertFalse(provision.load_role(self.root,'exposure.json')['enabled'])
        self.assertEqual((self.root/'exposure.json').read_bytes(),policy)
        with self.assertRaises(ValueError):
            provision.load_role(self.root,'github.json')

    def test_role_interface_rejects_unknown_names_and_path_escape(self):
        provision.provision(self.root,self.env)
        for name in ('unknown.json','../exposure.json','',str(self.root/'exposure.json')):
            with self.subTest(name=name),self.assertRaises(ValueError):
                provision.load_role(self.root,name)

    def test_policy_reader_and_writer_share_node_consumers_4096_byte_bound(self):
        provision.provision(self.root,self.env)
        path=self.root/'exposure.json'
        original=path.read_bytes()
        path.write_bytes(original+b' '*(4096-len(original)))
        control=provision.load_role(self.root,'exposure.json')
        self.assertFalse(control['enabled'])
        path.write_bytes(path.read_bytes()+b' ')
        with self.assertRaises(ValueError):
            provision.load_role(self.root,'exposure.json')
        self.assertEqual(path.stat().st_size,4097)
        with self.assertRaises(ValueError):
            provision.validate_role('exposure.json',{**control,'revision':'x'*4096})
        empty_revision=json.dumps({**control,'revision':''},separators=(',',':')).encode('utf-8')
        exact={**control,'revision':'x'*(4096-len(empty_revision))}
        with self.assertRaises(ValueError):
            provision.validate_role('exposure.json',exact)  # The writer also emits its trailing newline.
        provision.validate_role('exposure.json',{**exact,'revision':exact['revision'][:-1]})

    def test_repeat_without_environment_preserves_operator_choices(self):
        provision.provision(self.root,self.env)
        path=self.root/'desktop.json'
        data=json.loads(path.read_text());data.update(fps=17,stretch=False)
        path.write_text(json.dumps(data),encoding='utf-8')
        policy=self.root/'exposure.json'
        data=json.loads(policy.read_text());data.update(enabled=True,revision='operator-edit')
        policy.write_text(json.dumps(data),encoding='utf-8')
        before=self.snapshots()
        self.assertTrue(provision.provision(self.root,{}))
        changed={key:'replacement' for key in self.env}
        self.assertTrue(provision.provision(self.root,changed))
        self.assertEqual(self.snapshots(),before)
        self.assertEqual(desktop_config(path).fps,17)

    def test_invalid_fresh_inputs_do_not_publish_any_role(self):
        for delta in ({'CSOS_GH_TOKEN_EXPIRES':''},{'CSOS_GH_TOKEN_NO_EXPIRY':'1'},
                      {'CSOS_GH_TOKEN_EXPIRES':'2026-02-30'},
                      {'CSOS_GH_TOKEN_EXPIRES':'20261202'},
                      {'CSOS_BRIDGE_USER':'bad:name'}, {'CSOS_GH_TOKEN':'secret\nvalue'},
                      {'CSOS_CXL_PIN':'é'}, {'CSOS_BRIDGE_PASSWORD':'bad\rsecret'}):
            with self.subTest(delta=list(delta)),self.assertRaises(ValueError) as error:
                provision.provision(self.root,{**self.env,**delta})
            self.assertNotIn('secret',str(error.exception))
            self.assertFalse(self.root.exists())

    def test_expired_expiry_is_preserved_and_public_is_explicit(self):
        env={**self.env,'CSOS_GH_TOKEN_EXPIRES':'2000-01-01','CSOS_EXPOSE_PUBLIC':'1'}
        provision.provision(self.root,env)
        state=provision.load_state(self.root)
        self.assertTrue(state.exposure['enabled'])
        self.assertEqual(state.exposure['token_expires'],'2000-01-01')
        (self.root/'exposure.json').unlink()
        env.pop('CSOS_GH_TOKEN_EXPIRES');env['CSOS_GH_TOKEN_NO_EXPIRY']='1'
        provision.provision(self.root,env)
        self.assertIsNone(provision.load_state(self.root).exposure['token_expires'])

    def test_bad_existing_record_is_neither_imported_nor_overwritten(self):
        provision.provision(self.root,self.env)
        path=self.root/'github.json'
        for text in ('{"GH_TOKEN":"old"}', '{"version":true,"token":"x"}',
                     '{"version":1,"token":"first","token":"second"}', '{'):
            path.write_text(text,encoding='utf-8');before=self.snapshots()
            with self.subTest(text=text),self.assertRaises(ValueError):
                provision.provision(self.root,self.env)
            self.assertEqual(self.snapshots(),before)

    def test_interrupted_publication_keeps_complete_roles_and_retry_finishes(self):
        real_link=os.link
        def fail_second(source,target,**kwargs):
            if Path(target).name=='desktop.json':raise OSError('fixture publication fault')
            return real_link(source,target,**kwargs)
        with patch.object(provision.os,'link',side_effect=fail_second),self.assertRaises(OSError):
            provision.provision(self.root,self.env)
        self.assertEqual(set(self.snapshots()),{'bridge.json'})
        self.assertEqual(bridge_config(self.root/'bridge.json').username,'fixture-user')
        with self.assertRaises(FileNotFoundError):provision.load_state(self.root)
        before=(self.root/'bridge.json').read_bytes()
        self.assertTrue(provision.provision(self.root,self.env))
        self.assertEqual((self.root/'bridge.json').read_bytes(),before)

    def test_concurrent_valid_winner_is_preserved(self):
        real_link=os.link
        def another_writer(source,target,**kwargs):
            if Path(target).name=='bridge.json':
                Path(target).write_text('{"version":1,"username":"winner","password":"winner-pass"}')
                Path(target).chmod(0o600)
            return real_link(source,target,**kwargs)
        with patch.object(provision.os,'link',side_effect=another_writer):
            self.assertTrue(provision.provision(self.root,self.env))
        self.assertEqual(bridge_config(self.root/'bridge.json').username,'winner')

    def test_failed_flush_never_publishes_truncated_configuration(self):
        with patch.object(provision.os,'fsync',side_effect=OSError('fixture flush failure')):
            with self.assertRaises(OSError):provision.provision(self.root,self.env)
        self.assertEqual(self.snapshots(),{})
        self.assertTrue(provision.provision(self.root,self.env))

    def test_cli_sanitizes_errors_and_distinguishes_not_configured(self):
        for env,expected in (({},0),({**self.env,'CSOS_GH_TOKEN':'secret\nvalue'},2)):
            output=io.StringIO()
            with patch.dict(os.environ,env,clear=True),contextlib.redirect_stdout(output),contextlib.redirect_stderr(output):
                self.assertEqual(provision.main(['--state',str(self.root)]),expected)
            self.assertNotIn('secret',output.getvalue())
            self.assertNotIn('ready',output.getvalue().lower())

    @unittest.skipUnless(os.name=='posix','Linux permission and no-follow contract')
    def test_private_modes_and_symlink_refusal(self):
        provision.provision(self.root,self.env)
        self.assertEqual(self.root.stat().st_mode&0o777,0o700)
        for path in self.root.iterdir():self.assertEqual(path.stat().st_mode&0o777,0o600)
        target=self.root/'github.json';outside=self.root.parent/'outside.json'
        target.rename(outside);target.symlink_to(outside)
        with self.assertRaises((ValueError,OSError)):provision.load_state(self.root)
        target.unlink();outside.rename(target);target.chmod(0o644)
        with self.assertRaises(ValueError):provision.load_state(self.root)


if __name__=='__main__':unittest.main()

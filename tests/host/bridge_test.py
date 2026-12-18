import base64
from contextlib import redirect_stderr
import io
import json
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch
from websockify.auth_plugins import AuthenticationError,BasicHTTPAuth
from websockify.websocketproxy import WebSocketProxy
try:
    from csos_host.bridge import BridgeConfig,FramedBasicHTTPAuth,create_proxy,load_config,main
except ImportError:
    BridgeConfig=FramedBasicHTTPAuth=create_proxy=load_config=main=None


class BridgeTests(unittest.TestCase):
    def setUp(self):
        self.assertIsNotNone(BridgeConfig,'The source authenticated bridge needs its new-pair owner')
        self.config=BridgeConfig('fixture-user','fixture-only')
    def test_explicit_idle_config_and_actual_library_proxy_preserve_loopback_roles(self):
        with patch('socket.socket',side_effect=AssertionError('Construction must not bind or connect')):
            proxy=create_proxy(self.config)
        self.assertIsInstance(proxy,WebSocketProxy)
        self.assertIsInstance(proxy.auth_plugin,BasicHTTPAuth)
        self.assertEqual((proxy.listen_host,proxy.listen_port,proxy.target_host,proxy.target_port),
                         ('127.0.0.1',8089,'127.0.0.1',5901))
        self.assertEqual(proxy.RequestHandlerClass.buffer_size,4096)
        self.assertTrue(proxy.only_upgrade) # No unauthenticated filesystem HTTP serving.
        self.assertFalse(proxy.daemon);self.assertFalse(proxy.verbose)
        self.assertNotIn('fixture-only',repr(self.config))
        for kwargs in ({'listen_port':True},{'target_port':0},{'listen_port':65536},{'target_port':'5901'}):
            with self.assertRaises(ValueError):create_proxy(self.config,**kwargs)
    def test_fresh_schema_rejects_old_unknown_duplicate_or_missing_fields(self):
        base={'version':1,'username':'fixture-user','password':'fixture-only'}
        with tempfile.TemporaryDirectory() as directory:
            path=Path(directory)/'bridge.json'
            path.write_text(json.dumps(base),encoding='utf-8');self.assertEqual(load_config(path),self.config)
            for value in (None,[],{'username':'fixture-user','password':'fixture-only','cxl_pin':'old'},
                          {**base,'version':True},{**base,'version':2},{**base,'listen_host':'0.0.0.0'},
                          {**base,'username':''},{**base,'username':'bad:user'},{**base,'password':'x\r\nsecret'},
                          {**base,'username':'é'},{**base,'username':'a'*65},{**base,'password':'a'*129}):
                path.write_text(json.dumps(value),encoding='utf-8')
                with self.subTest(value=type(value).__name__),self.assertRaises(ValueError):load_config(path)
            path.write_text('{"version":1,"username":"one","username":"two","password":"fixture-only"}',encoding='utf-8')
            with self.assertRaises(ValueError):load_config(path)
    def test_actual_upstream_basic_verification_and_framed_refusals(self):
        auth=FramedBasicHTTPAuth('fixture-user:fixture-only')
        correct='Basic '+base64.b64encode(b'fixture-user:fixture-only').decode('ascii')
        self.assertIsNone(auth.authenticate({'Authorization':correct},'127.0.0.1',5901))
        wrong='Basic '+base64.b64encode(b'fixture-user:incorrect').decode('ascii')
        for value,code in ((None,401),(wrong,401),('Bearer arbitrary',403),('Basic A',403),
                           ('Basic '+base64.b64encode(b'no-separator').decode('ascii'),403)):
            with self.subTest(code=code),self.assertRaises(AuthenticationError) as error:
                auth.authenticate({} if value is None else {'Authorization':value},'127.0.0.1',5901)
            self.assertEqual(error.exception.code,code)
            self.assertEqual(error.exception.headers.get('Content-Length'),'0')
            self.assertNotIn('fixture-only',str(error.exception))
            if code==401:self.assertEqual(error.exception.headers['WWW-Authenticate'],'Basic realm="Websockify"')
    def test_explicit_ephemeral_test_ports_do_not_change_loopback_or_global_handler(self):
        from websockify.websocketproxy import ProxyRequestHandler
        previous=ProxyRequestHandler.buffer_size
        proxy=create_proxy(self.config,listen_port=18089,target_port=15901)
        self.assertEqual((proxy.listen_port,proxy.target_port),(18089,15901))
        self.assertEqual(ProxyRequestHandler.buffer_size,previous)
    def test_cli_invalid_config_is_sanitized_and_never_opens_proxy(self):
        with tempfile.TemporaryDirectory() as directory:
            path=Path(directory)/'private.json';path.write_text('{"password":"fixture-only"}',encoding='utf-8')
            output=io.StringIO()
            with patch('csos_host.bridge.create_proxy',side_effect=AssertionError('Invalid config must not open')),redirect_stderr(output):
                self.assertEqual(main(['--config',str(path)]),2)
            self.assertNotIn('fixture-only',output.getvalue());self.assertIn('invalid',output.getvalue())
    def test_cli_reports_upstream_bind_exit_as_failure_and_normal_shutdown_as_success(self):
        with tempfile.TemporaryDirectory() as directory:
            path=Path(directory)/'bridge.json';path.write_text(json.dumps({'version':1,'username':'fixture-user','password':'fixture-only'}),encoding='utf-8')
            class Library:
                def start_server(self):raise SystemExit(0) # Upstream bind-error path.
            with patch('csos_host.bridge.sys.platform','linux'),patch('csos_host.bridge.multiprocessing.set_start_method'),patch('csos_host.bridge.create_proxy',return_value=Library()),redirect_stderr(io.StringIO()):
                self.assertEqual(main(['--config',str(path)]),1)
            class Clean:
                def start_server(self):return None
            with patch('csos_host.bridge.sys.platform','linux'),patch('csos_host.bridge.multiprocessing.set_start_method'),patch('csos_host.bridge.create_proxy',return_value=Clean()):
                self.assertEqual(main(['--config',str(path)]),0)

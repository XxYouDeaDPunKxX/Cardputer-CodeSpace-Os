"""Source0592cf7 authenticated loopback bridge through websockify0.13.0.

No listener/configuration read on import. The foreground Linux process owns the
library proxy/children; Supervisor supplies the existing process-group lifetime.
"""
import argparse
import binascii
from dataclasses import dataclass,field
import json
import multiprocessing
from pathlib import Path
import sys
from websockify.auth_plugins import AuthenticationError,BasicHTTPAuth
from websockify.websocketproxy import ProxyRequestHandler,WebSocketProxy
from . import protocol


@dataclass(frozen=True)
class BridgeConfig:
    username: str=field(repr=False)
    password: str=field(repr=False)

    def __post_init__(self):
        protocol._ascii(self.username,64,required=True)
        protocol._ascii(self.password,128,required=True)
        if ':' in self.username:raise ValueError('Invalid service username')


def load_config(path):
    def unique(pairs):
        result={}
        for key,value in pairs:
            if key in result:raise ValueError('Duplicate bridge configuration field')
            result[key]=value
        return result
    data=json.loads(Path(path).read_text(encoding='utf-8'),object_pairs_hook=unique)
    if (not isinstance(data,dict) or set(data)!={'version','username','password'} or
            type(data['version']) is not int or data['version']!=1):
        raise ValueError('A fresh version1 bridge configuration is required')
    return BridgeConfig(data['username'],data['password'])


class FramedBasicHTTPAuth(BasicHTTPAuth):
    def authenticate(self, headers, target_host, target_port):
        try:return super().authenticate(headers,target_host,target_port)
        except binascii.Error:
            raise AuthenticationError(response_code=403,response_headers={'Content-Length':'0'}) from None
        except AuthenticationError as error:
            error.headers=dict(error.headers);error.headers['Content-Length']='0'
            raise


class _BoundedHandler(ProxyRequestHandler):
    buffer_size=4096


def create_proxy(config, *, listen_port=8089,target_port=5901):
    if not isinstance(config,BridgeConfig):raise ValueError('Validated bridge configuration is required')
    if any(type(port) is not int or not 1<=port<=65535 for port in (listen_port,target_port)):
        raise ValueError('Invalid loopback bridge port')
    return WebSocketProxy(RequestHandlerClass=_BoundedHandler,
                          listen_host='127.0.0.1',listen_port=listen_port,
                          target_host='127.0.0.1',target_port=target_port,
                          auth_plugin=FramedBasicHTTPAuth(config.username+':'+config.password))


def main(argv=None):
    parser=argparse.ArgumentParser(description='CS OS authenticated loopback bridge')
    parser.add_argument('--config',required=True,help='Fresh version1 private service Basic JSON file')
    args=parser.parse_args(argv)
    try:config=load_config(args.config)
    except (OSError,ValueError):
        print('Bridge configuration is missing or invalid.',file=sys.stderr);return 2
    if sys.platform!='linux':
        print('The bridge service requires Linux.',file=sys.stderr);return 2
    multiprocessing.set_start_method('fork',force=True)
    try:create_proxy(config).start_server()
    except (OSError,ValueError,SystemExit):
        # Upstream reports bind failure with SystemExit(0). It is not a ready
        # listener; preserve a failing service result for the existing supervisor.
        print('The loopback bridge could not start.',file=sys.stderr);return 1
    return 0


if __name__=='__main__':raise SystemExit(main())

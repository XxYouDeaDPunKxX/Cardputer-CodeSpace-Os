"""Opt-in actual private-X/new-pair/P lease and independent Node consumer.

No live Codespaces activity RPC, cloud publication or existing desktop is used.
"""
import json
import os
from pathlib import Path
import shutil
import socket
import subprocess
import sys
import tempfile
from threading import Thread

from test_linux_desktop import isolated_display, require, wait_for, authenticate, send


def main():
    require(sys.platform == 'linux', 'Actual presence qualification requires Linux')
    require(shutil.which('node') is not None, 'The source presence consumer requires Node')
    from csos_host.presence import Lease
    from csos_host.server import DesktopServer, HostConfig
    root = Path(__file__).resolve().parents[1]
    module = root / 'host/presence_rpc.cjs'
    with isolated_display() as display, tempfile.TemporaryDirectory(prefix='csos-presence-') as name:
        path = Path(name) / 'lease.json'
        service = DesktopServer(HostConfig(display, 'isolated-presence-fixture'),
                                presence_factory=lambda: Lease(path))
        listener = socket.create_server(('127.0.0.1', 0))
        outcome = []
        worker = Thread(target=lambda: outcome.append(service.run(listener)))
        worker.start()
        peer = None
        def active():
            script = 'const {leaseActive}=require(process.argv[1]);console.log(leaseActive(process.argv[2]));'
            return subprocess.check_output(['node', '-e', script, str(module), str(path)],
                                           text=True, timeout=5).strip() == 'true'
        try:
            with socket.create_connection(listener.getsockname(), timeout=5) as probe:
                authenticate(probe, 'isolated-presence-fixture', role=0)
                require(not path.exists(), 'Probe created presence')
            owners = []
            for attempt in range(2):
                peer = socket.create_connection(listener.getsockname(), timeout=5)
                context = authenticate(peer, 'isolated-presence-fixture')
                require(not path.exists(), 'Authentication alone created presence')
                send(peer, context, 'P')
                wait_for(path.is_file, 'Actual authenticated P did not publish presence')
                record = json.loads(path.read_text())
                require(record['pid'] == os.getpid(), 'Lease process identity differs')
                require(active(), 'Independent Node consumer rejected actual Linux process lease')
                owners.append(record['owner'])
                if attempt == 0:
                    peer.close(); peer = None
                    wait_for(lambda: not path.exists(), 'Peer EOF did not revoke presence')
                else:
                    service.request_close()
                    wait_for(lambda: not path.exists(), 'Service stop did not revoke presence')
            require(owners[0] != owners[1], 'Replacement reused the previous presence owner')
            require(not active(), 'Node consumer retained revoked presence')
        finally:
            if peer is not None:
                peer.close()
            service.request_close(); worker.join(5)
            require(not worker.is_alive() and service.cleanup_complete, 'Owned desktop cleanup incomplete')
        require(outcome == [True], 'Actual desktop stopped with a resource fault')
    print(json.dumps({'actual_x11': True, 'authenticated_p_only': True, 'actual_process_identity': True,
                      'independent_node_consumer': True, 'eof_revocation': True, 'stop_revocation': True,
                      'fresh_owner': True, 'owned_cleanup': True, 'live_activity_rpc_sent': False}))


if __name__ == '__main__':
    main()

"""Explicit Linux foreground service, behind the separately authenticated bridge."""
import argparse
import signal
import socket
import sys
from threading import Event
from .server import DesktopServer,load_config
from .presence import Lease


def main():
    parser=argparse.ArgumentParser(description='CS OS paired Linux desktop service')
    parser.add_argument('--config',required=True,help='Fresh version1 desktop host JSON file')
    parser.add_argument('--presence-lease',help='Absolute private authenticated-P lease path')
    args=parser.parse_args()
    try: config=load_config(args.config)
    except (OSError,ValueError):
        print('Host configuration is missing or invalid.',file=sys.stderr); return 2
    if sys.platform!='linux':
        print('The desktop service requires Linux/X11.',file=sys.stderr); return 2
    service=DesktopServer(config,presence_factory=(lambda:Lease(args.presence_lease)) if args.presence_lease else None)
    # Python executes signal handlers in the main thread. A plain flag avoids
    # acquiring a service lock interrupted by that same handler; run polls it.
    stopped=[False]
    def stop(signum, frame): stopped[0]=True
    previous={sig:signal.signal(sig,stop) for sig in (signal.SIGINT,signal.SIGTERM)}
    try:
        try: listener=socket.create_server(('127.0.0.1',5901))
        except OSError:
            print('The loopback desktop listener could not start.',file=sys.stderr); return 1
        success=service.run(listener,stop_requested=lambda:stopped[0])
        if not service.cleanup_complete:
            print('Desktop cleanup is incomplete; resources remain owned while retrying.',file=sys.stderr)
            pause=Event()
            while not service.retry_cleanup(): pause.wait(1)
        if not success:
            print('Desktop service stopped with a resource or startup fault.',file=sys.stderr)
        return 0 if success else 1
    finally:
        for sig,handler in previous.items(): signal.signal(sig,handler)


if __name__=='__main__': raise SystemExit(main())

"""Owned host handshake; desktop producers belong to the later session owner."""
from dataclasses import dataclass
from time import monotonic
import secrets
from . import protocol


@dataclass(frozen=True)
class DesktopFacts:
    width: int
    height: int
    name: str
    capabilities: int


@dataclass(frozen=True)
class AuthenticatedSession:
    request: protocol.Request
    session: int
    desktop: DesktopFacts
    socket: object


class DesktopUnavailable(protocol.ProtocolError):
    reason = 5


def _facts(provider):
    facts = provider()
    if not isinstance(facts,DesktopFacts):
        raise DesktopUnavailable("Desktop is unavailable")
    if (not protocol._integer(facts.width,1,65535) or not protocol._integer(facts.height,1,65535)
            or not protocol._integer(facts.capabilities,0,protocol.KNOWN_CAPABILITIES)
            or facts.capabilities & protocol.REQUIRED_DESKTOP_CAPABILITIES != protocol.REQUIRED_DESKTOP_CAPABILITIES):
        raise DesktopUnavailable("Desktop facts are invalid")
    try:
        protocol._ascii(facts.name,63)
    except protocol.ProtocolError as error:
        raise DesktopUnavailable("Desktop facts are invalid") from error
    return facts


def _remaining(sock,deadline,poll=False):
    remaining = deadline-monotonic()
    if remaining<=0:
        raise TimeoutError("Handshake deadline expired")
    sock.settimeout(min(.1,remaining) if poll else remaining)


def _receive(sock,size,deadline,cancelled):
    while True:
        if cancelled is not None and cancelled():
            raise ConnectionAbortedError('Handshake cancelled')
        _remaining(sock,deadline,cancelled is not None)
        try:
            return sock.recv(size)
        except TimeoutError:
            if cancelled is None: raise


def _exact(sock,size,deadline,cancelled=None):
    data = bytearray()
    while len(data)<size:
        part = _receive(sock,size-len(data),deadline,cancelled)
        if not part:
            raise protocol.ProtocolError("Truncated handshake")
        data.extend(part)
    return bytes(data)


def authenticate(sock, pin, desktop_provider, *, cancelled=None):
    """Consume one owned socket; return a live socket only for desktop role.

    The provider reads actual desktop availability/facts. No capture, input,
    presence or media producer is passed here or started by authentication.
    """
    deadline = monotonic()+10
    accepted_sent = False
    try:
        protocol._ascii(pin,64,required=True)
        initial = _facts(desktop_provider)
        session = secrets.randbelow(0xffffffff)+1
        hello = protocol.challenge(session,secrets.token_bytes(16),initial.capabilities)
        _remaining(sock,deadline); sock.sendall(hello)
        request = protocol.parse_reply(hello,_exact(sock,54,deadline,cancelled),pin)
        current = _facts(desktop_provider)
        if request.capabilities & ~current.capabilities:
            raise DesktopUnavailable("Desktop capabilities changed")
        accepted = protocol.acceptance(hello,request,current.width,current.height,current.name)
        _remaining(sock,deadline); sock.sendall(accepted)
        accepted_sent = True
        if request.role==0:
            # Preserve the reference client-owned probe close: closing here
            # immediately can race a firmware task that has not drained O yet.
            if _receive(sock,1,deadline,cancelled):
                raise protocol.ProtocolError("Probe sent session data")
            sock.close()
            return AuthenticatedSession(request,session,current,None)
        sock.settimeout(10)
        return AuthenticatedSession(request,session,current,sock)
    except Exception as error:
        try:
            if (isinstance(error,protocol.ProtocolError) and not accepted_sent and
                    not (cancelled is not None and cancelled())):
                # Reference goodbye bound: never wait for a stalled peer merely
                # to report refusal. No raw PIN/request bytes enter diagnostics.
                try:
                    sock.settimeout(.5); sock.sendall(b"X"+bytes([error.reason]))
                except OSError:
                    pass
        finally:
            sock.close()
        raise

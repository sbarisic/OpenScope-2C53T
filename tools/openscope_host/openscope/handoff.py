"""Cooperative stream-to-instrument transition. No text until binary status passes."""
import hashlib
import os
import time
from pathlib import Path
from contextlib import contextmanager

from . import stream
from .link import NoDevice


def mailbox(identity):
    digest = hashlib.sha256(identity.encode()).hexdigest()
    return Path.home() / ".openscope" / digest


@contextmanager
def owner(identity):
    path = mailbox(identity)
    path.parent.mkdir(mode=0o700, parents=True, exist_ok=True)
    # The exclusive serial handle serializes owners. A stale token from a
    # crashed process must never stop a new recording.
    token = os.urandom(16).hex()
    path.write_text(token, encoding="ascii")
    try:
        yield lambda: path.with_suffix("." + token).exists()
    finally:
        path.unlink(missing_ok=True)
        path.with_suffix("." + token).unlink(missing_ok=True)


def finish_capture(identity, timeout=12):
    path = mailbox(identity)
    try:
        token = path.read_text(encoding="ascii")
    except FileNotFoundError:
        return
    if len(token) != 32 or any(x not in "0123456789abcdef" for x in token):
        raise NoDevice("Unrecognized recording owner")
    deadline = time.monotonic() + timeout
    signal = path.with_suffix("." + token)
    signal.touch()
    try:
        while path.exists():
            if time.monotonic() >= deadline:
                raise NoDevice("Recording has not closed. Check the owning client.")
            time.sleep(.1)
    finally:
        signal.unlink(missing_ok=True)


def instrument(link, timeout=20):
    """Return an open link pinned to one USB serial, even across renumbering."""
    p = stream.select(None if link.identity else link.requested, link.identity)
    link.identity = p.serial_number
    finish_capture(link.identity)
    link.open()
    try:
        try:
            mode = stream.capabilities(link._ser)["mode"]
        except stream.Refused:
            # Legacy instruments lack CAPS. Device.open still requires STATUS.
            return
        if mode == 0:
            route = stream.request(link._ser, 0x2e, b"", 0x98)
            if len(route) != 3 or route[2]:
                raise NoDevice("Mode change pending")
            return
        if mode not in (1, 3, 6):
            raise NoDevice("Capture busy or FPGA switching")
        try:
            link.write(stream.packet(0x34, b"FWC1"))
            time.sleep(.2)
        except OSError:
            pass  # reset may have already disconnected USB
        link.close()
        deadline = time.monotonic() + timeout
        while time.monotonic() < deadline:
            time.sleep(.35)
            try:
                link.open()
                if stream.capabilities(link._ser)["mode"] == 0:
                    return
            except (NoDevice, OSError):
                pass
            link.close()
        raise NoDevice("Instrument did not return on the same USB serial")
    except BaseException:
        link.close()
        raise

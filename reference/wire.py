# SPDX-License-Identifier: GPL-3.0-only
"""Draft 1 datagrams. Identity authentication belongs outside this codec."""

from dataclasses import dataclass
import re
from struct import Struct

from control import Reply, Request

HEADER = Struct(">2sBB12s12sQ")
COMMAND = Struct(">QQQh")
ECHO = Struct(">BBQ")
STATE = Struct(">QQh")
OFFER = Struct(">Q")
SAMPLE = Struct(">QQhBB")
KINDS = {1: "claim", 2: "drive", 3: "heartbeat", 4: "stop", 8: "function"}
CODES = {name: code for code, name in KINDS.items()}
RESULTS = ("accepted", "identity", "target", "format", "version", "boot",
           "kind", "demand", "ticket", "offer", "session", "direction")


@dataclass(frozen=True)
class Offer:
    sender: str
    target: str
    boot: int
    ticket: int


@dataclass(frozen=True)
class Telemetry:
    sender: str
    target: str
    boot: int
    sequence: int
    session: int
    demand: int
    motion: int  # 0 unknown, 1 stationary, 2 moving
    tripped: bool
    functions: int | None = None


def require(condition):
    if not condition:
        raise ValueError("invalid draft 1 datagram")


def number(value, minimum=0):
    require(type(value) is int and minimum <= value < 2**64)
    return value


def demand(value):
    require(type(value) is int and -1000 <= value <= 1000)
    return value


def identifier(name):
    require(isinstance(name, str) and re.fullmatch(r"[A-Za-z0-9_-]{1,12}", name))
    return name.encode("ascii")


def header(kind, sender, target, boot):
    require(sender != target)
    return HEADER.pack(b"RR", 1, kind, identifier(sender), identifier(target), number(boot, 1))


def command(r):
    require(type(r.version) is int and r.version == 1 and r.kind in CODES)
    require((number(r.session) > 0) == (r.kind in ("drive", "heartbeat", "function")))
    require((number(r.ticket) > 0) == (r.kind != "stop"))
    if r.kind == "function":
        require(0 <= demand(r.demand) <= 15)
    else:
        require(demand(r.demand) == 0 or r.kind == "drive")
    return COMMAND.pack(number(r.request_id, 1), r.session, r.ticket, r.demand)


def encode(message):
    m = message
    if isinstance(m, Request):
        body = command(m)
        return header(CODES[m.kind], m.sender, m.target, m.boot) + body
    if isinstance(m, Offer):
        return header(5, m.sender, m.target, m.boot) + OFFER.pack(number(m.ticket, 1))
    if isinstance(m, Telemetry):
        require(type(m.motion) is int and m.motion in (0, 1, 2))
        require(type(m.tripped) is bool and not (m.tripped and m.session))
        require(m.session or not m.demand)
        body = SAMPLE.pack(number(m.sequence, 1), number(m.session),
                           demand(m.demand), m.motion, m.tripped)
        if m.functions is not None:
            require(number(m.functions) <= 255 and (m.session or not m.functions))
            return header(9, m.sender, m.target, m.boot) + body + bytes([m.functions])
        return header(7, m.sender, m.target, m.boot) + body
    if isinstance(m, Reply):
        r = m.request
        body = command(r)
        if m.result == "accepted":
            require(m.boot == r.boot)
            if r.kind == "stop":
                require(not (m.session or m.ticket or m.demand))
            else:
                require(m.session == (r.session or r.ticket) and m.ticket > r.ticket)
                require(r.kind in ("heartbeat", "function") or m.demand == r.demand)
        else:
            require(m.ticket == 0)
        require(m.session or not m.demand)
        echo = ECHO.pack(CODES[r.kind], RESULTS.index(m.result), number(r.boot, 1))
        state = STATE.pack(number(m.session), number(m.ticket), demand(m.demand))
        return header(6, r.target, r.sender, m.boot) + echo + body + state
    raise ValueError("unknown message")


def decode(data):
    """Validate the entire frame before handing anything to a state machine."""
    require(isinstance(data, bytes) and len(data) >= HEADER.size)
    magic, version, kind, source, dest, boot = HEADER.unpack_from(data)
    require(magic == b"RR" and version == 1)
    sender, target = (field.rstrip(b"\0").decode("ascii") for field in (source, dest))
    body = data[HEADER.size:]
    if kind in KINDS:
        require(len(body) == COMMAND.size)
        rid, session, ticket, value = COMMAND.unpack(body)
        m = Request(sender, target, boot, KINDS[kind], session, ticket, value, version, rid)
    elif kind == 5:
        require(len(body) == OFFER.size)
        m = Offer(sender, target, boot, *OFFER.unpack(body))
    elif kind == 6:
        require(len(body) == ECHO.size + COMMAND.size + STATE.size)
        op, result, original_boot = ECHO.unpack_from(body)
        require(op in KINDS and result < len(RESULTS))
        rid, session, ticket, value = COMMAND.unpack_from(body, ECHO.size)
        original = Request(target, sender, original_boot, KINDS[op], session,
                           ticket, value, version, rid)
        m = Reply(original, RESULTS[result], boot, *STATE.unpack(body[-STATE.size:]))
    elif kind in (7, 9):
        require(len(body) == SAMPLE.size + (kind == 9))
        seq, session, value, motion, trip = SAMPLE.unpack_from(body)
        m = Telemetry(sender, target, boot, seq, session, value, motion, bool(trip),
                      body[-1] if kind == 9 else None)
    else:
        raise ValueError("unknown kind")
    # Share all field rules with the encoder, including canonical padding and booleans.
    require(encode(m) == data)
    return m


class Monitor:
    """Bound to one externally confirmed decoder incarnation. No control rights."""

    def __init__(self, decoder, recipient, boot, max_age):
        self.binding = (decoder, recipient, boot)
        self.max_age = number(max_age, 1)
        self.last = None
        self.now = self.received = 0

    def read(self, tick):
        self.now = number(tick, self.now)
        if self.now - self.received < self.max_age:
            return self.last
        return None

    def receive(self, data, authenticated_peer, tick):
        self.read(tick)
        m = decode(data)
        if not isinstance(m, Telemetry) or authenticated_peer != m.sender:
            return False
        if (m.sender, m.target, m.boot) != self.binding:
            return False
        if self.last and m.sequence <= self.last.sequence:
            return False
        self.last, self.received = m, tick
        return True

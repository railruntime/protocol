# SPDX-License-Identifier: GPL-3.0-only
"""Host-only logical model. No radio, authentication, motor or real-time loop."""

from dataclasses import dataclass


@dataclass(frozen=True)
class Request:
    sender: str
    target: str
    boot: int
    kind: str
    session: int = 0
    ticket: int = 0
    demand: int = 0
    version: int = 1
    request_id: int = 1


@dataclass(frozen=True)
class Reply:
    request: Request
    result: str
    boot: int
    session: int
    ticket: int
    demand: int


class Decoder:
    def __init__(self, name, peers, window):
        if not name or not peers or not all(peers) or type(window) is not int or window <= 0:
            raise ValueError("expected logical IDs and a positive tick window")
        self.name = name
        self.peers = frozenset(peers)
        self.window = window
        self.now = self.boot = 0
        self.tripped = False
        self.reboot()

    def reboot(self):
        self.boot += 1
        self.serial = 0
        self.standstill = False
        self.inhibit()

    def inhibit(self):
        self.owner = self.invited = None
        self.ticket = self.deadline = self.session = self.demand = 0
        self.direction = 0
        self.functions = self.whistle_start = 0

    def trip(self):
        self.tripped = True
        self.inhibit()

    def advance(self, tick):
        """Harness calls this even when the network is silent."""
        if type(tick) is not int or tick < self.now:
            raise ValueError("decoder time cannot go backwards")
        self.now = tick
        if tick - self.whistle_start >= 1000:
            self.functions &= ~4
        if self.ticket and tick >= self.deadline:
            self.inhibit()

    def _issue(self):
        self.serial += 1
        self.ticket = self.serial
        self.expires = self.now + self.window

    def authorize(self, peer):
        """Explicit local action. Only one outstanding offer or owner."""
        if peer not in self.peers or self.tripped or self.ticket:
            raise ValueError("cannot authorize")
        self.invited = peer
        self._issue()
        self.deadline = self.expires
        return self.ticket

    def receive(self, request, authenticated_peer, tick):
        self.advance(tick)
        result = self._apply(request, authenticated_peer)
        return Reply(request, result, self.boot, self.session,
                     self.ticket if result == "accepted" else 0, self.demand)

    def _apply(self, r, peer):
        if peer not in self.peers or peer != r.sender:
            return "identity"
        if r.target != self.name:
            return "target"
        if any(type(n) is not int for n in
               (r.version, r.boot, r.session, r.ticket, r.demand)):
            return "format"
        if r.version != 1:
            return "version"
        if r.boot != self.boot:
            return "boot"
        if r.kind == "stop":
            self.inhibit()
            return "accepted"
        if r.kind not in ("claim", "drive", "heartbeat", "function"):
            return "kind"
        if r.kind == "function" and not 0 <= r.demand <= 15:
            return "demand"
        if r.kind not in ("drive", "function") and r.demand != 0:
            return "demand"
        if not self.ticket or r.ticket != self.ticket:
            return "ticket"
        if r.kind == "claim":
            if peer != self.invited or r.session:
                return "offer"
            self.session = self.ticket
            self.owner, self.invited = peer, None
        else:
            if peer != self.owner or r.session != self.session:
                return "session"
            if r.kind == "function":
                mask = 1 << (r.demand & 7)
                if r.demand & 8:
                    self.functions |= mask
                    if mask == 4:
                        self.whistle_start = self.now
                else:
                    self.functions &= ~mask
            elif r.kind == "drive":
                if not -1000 <= r.demand <= 1000:
                    return "demand"
                if r.demand:
                    sign = 1 if r.demand > 0 else -1
                    if sign != self.direction and (self.demand or self.standstill is not True):
                        # A later sensor change must never make this request executable.
                        self.inhibit()
                        return "direction"
                    self.direction = sign
                    self.standstill = False
                elif self.demand:
                    self.standstill = False
                self.demand = r.demand

        # Anchor authority to issue time, so delayed delivery cannot buy a new window.
        self.deadline = self.expires
        self._issue()
        return "accepted"


class Throttle:
    def __init__(self, name):
        self.name = name
        self.serial = 0
        self.reset()

    def reset(self):
        self.pending = None
        self.session = self.ticket = self.demand = 0
        self.display = "inhibited"

    def claim(self, target, boot, ticket):
        if self.display != "inhibited" or not ticket:
            raise ValueError("reset and obtain a fresh offer")
        self.target, self.boot, self.ticket = target, boot, ticket
        return self._send("claim", 0)

    def update(self, demand=None):
        if self.display != "accepted" or not self.session:
            raise ValueError("no confirmed session")
        return self._send("heartbeat" if demand is None else "drive",
                          0 if demand is None else demand)

    def _send(self, kind, demand):
        self.display = "uncertain"
        self.serial += 1
        self.pending = Request(self.name, self.target, self.boot, kind,
                               self.session, self.ticket, demand, request_id=self.serial)
        return self.pending

    def stop(self, target, boot):
        self.reset()
        self.target, self.boot = target, boot
        return self._send("stop", 0)

    def acknowledge(self, reply, authenticated_decoder):
        if (not self.pending or reply.request != self.pending or
                authenticated_decoder != self.target or reply.boot != self.boot):
            return False
        self.pending = None
        if reply.result != "accepted":
            self.display = "rejected"
        elif reply.request.kind == "stop":
            self.reset()
        else:
            self.session, self.ticket = reply.session, reply.ticket
            self.demand = reply.demand
            self.display = "accepted"
        return True

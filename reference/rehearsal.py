# SPDX-License-Identifier: GPL-3.0-only
"""Synthetic serial consoles for practicing the pairing utility without boards."""


class Console:
    def __init__(self, role, identity, address):
        self.role = role
        self.identity = identity
        self.address = address
        self.peer = "-"
        self.live = False
        self.pending = bytearray()
        self.reply = b""

    def reset_input_buffer(self):
        self.reply = b""

    def write(self, data):
        self.pending.extend(data)
        if self.pending.endswith(b"\n"):
            line = bytes(self.pending[:-1])
            self.pending.clear()
            if line == b"RR INFO":
                self.reply = (f"RR INFO {self.role} {self.identity} {self.address} "
                              f"{self.peer} {int(self.live)}\n").encode()
            elif (len(line) == 172 and line.startswith(b"RR BIND " + self.identity.encode())
                  and self.peer == "-"):
                self.peer = line[20:32].decode()
                self.reply = b"RR SAVED\n"
            elif line == b"RR DROP " + self.identity.encode():
                self.peer = "-"
                self.live = False
                self.reply = b"RR SAVED\n"
            else:
                self.reply = b"RR REJECTED\n"
        return len(data)

    def flush(self):
        pass

    def readline(self):
        reply, self.reply = self.reply, b""
        return reply


def run(pair):
    print("Rehearsal only. Synthetic devices, storage and radio reports. No serial ports opened.")
    decoder = Console(1, "ABCDEFGHIJKL", "021234567890")
    throttle = Console(2, "MNOPQRSTUVWX", "021234567891")
    baseline = pair.check(decoder, throttle, unpaired=True)
    pair.bind(decoder, throttle, baseline)
    print("Simulating both devices reporting fresh verification after restart.")
    decoder.live = throttle.live = True
    pair.check(decoder, throttle, expected=baseline)
    print("Remove the decoder binding first.")
    pair.revoke(decoder)
    print("Simulating an interruption between revocations.")
    try:
        pair.check(decoder, throttle, expected=baseline)
    except ValueError as exc:
        print(exc)
    else:
        raise RuntimeError("Expected the partial binding to be detected.")
    pair.revoke(throttle)
    pair.check(decoder, throttle, unpaired=True, expected=baseline)
    print("Rehearsal complete. Both synthetic identities survived revocation.")

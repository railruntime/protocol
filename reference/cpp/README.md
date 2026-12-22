# C++17 datagram codec and control model

Build [wire.cpp](wire.cpp) and include [wire.hpp](wire.hpp). These two files implement [draft 1](../../WIRE.md) under [GPL-3.0-only](../LICENSE). They require a C++17 standard library with `std::variant`. The codec uses fixed storage and supports builds with exceptions and RTTI disabled. Keep both `test_*.cpp` host drivers out of device builds.

## Encode a command

```cpp
// SPDX-License-Identifier: GPL-3.0-only
#include "wire.hpp"

int main() {
    using namespace railruntime::wire;
    const Command request{Operation::drive, 2, 1, 2, -250};
    const Message message{"A", "77", 1, request};
    std::uint8_t packet[max_size]{};
    const auto size = encode(message, packet, sizeof packet);
    if (!size) return 1;

    Message received{};
    if (!decode(packet, size, received)) return 2;
    const auto* drive = std::get_if<Command>(&received.body);
    return drive && drive->operation == Operation::drive && drive->demand == -250 ? 0 : 3;
}
```

This reproduces the `reverse` fixture in [vectors.json](../../vectors.json). The request fields are operation, request ID, session, ticket and signed demand. In a reply, the outer sender is the decoder and the embedded command belongs to the original throttle. The reply carries the original boot separately from the current header boot.

Use distinct message and byte buffers. Zero-fill unused ID bytes and keep the thirteenth byte zero. Encode returns the exact byte count, or zero on failure. Pass only the actual received datagram length to decode. Both functions leave output unchanged on failure, so always check the return value before using a buffer or message.

## Integration boundary

Decoded fields are untrusted. Validate the transport identity, intended recipient, boot, authorization and freshness before dispatch. The [Python control model](../control.py) illustrates these separate responsibilities. The C++ codec performs no session management, radio I/O, authentication or motor control.

## Standalone control

Build [control.cpp](control.cpp) with the codec and include [control.hpp](control.hpp). The state machines are single-threaded. Serialize local events, timer calls and packet delivery. The [test driver](test_control.cpp) exercises the [standalone scenarios](../../STANDALONE.md) through encoded packets. The following example demonstrates one logical claim, motion request and timeout with the transport omitted.

```cpp
// SPDX-License-Identifier: GPL-3.0-only
#include "control.hpp"

int main() {
    using namespace railruntime::control;
    Decoder decoder{"77", 1, 10};
    Throttle throttle{"A", "77", 1, 10, 0};
    constexpr Peer operator_a{"A", true, true};
    auto offer = decoder.authorize(operator_a, 0);
    if (!offer) return 1;
    auto claim = throttle.claim(*offer, "77", 0);
    if (!claim) return 2;
    auto grant = decoder.receive(*claim, operator_a, 1);
    if (!grant || !throttle.acknowledge(*grant, "77", 1)) return 3;
    auto drive = throttle.drive(250, 2);
    if (!drive) return 4;
    auto ack = decoder.receive(*drive, operator_a, 3, railruntime::wire::Motion::stationary);
    if (!ack || !throttle.acknowledge(*ack, "77", 3)) return 5;
    if (decoder.demand() != 250 || decoder.deadline() != 11) return 6;
    decoder.advance(11);
    throttle.advance(12);
    return decoder.inhibited() && throttle.display() == Display::stale ? 0 : 7;
}
```

### Adapter responsibilities

- Supply a unique nonzero decoder boot ID and bind the throttle to that confirmed incarnation. Authenticate the sender and obtain control and stop permissions from trusted provisioning. A `Peer` is an assertion by the caller. Never populate it from an incoming header alone.
- Call `advance` on each endpoint on a regular independent timer, including during silence or malformed traffic. The library has no background worker. The decoder window and throttle timeout are positive durations in local monotonic ticks. Ten ticks is illustrative. Getters reflect the last processed event.
- Pass fresh, independent motion feedback with the first nonzero request and after zero before reversing. Use unknown when uncertain. A local stop calls `inhibit`. A fault calls `trip`. Clearing a trip leaves control inhibited. Check decoder state after every event, including rejection. Requested demand and acknowledgements do not measure motion.
- The throttle permits one outstanding ordinary request. A pending request shows uncertain. A matched reply updates the display. At the local timeout measured from transmission, discard the grant and pending request. Stop preempts even an uncertain request. Discard queued motion and heartbeats on stop or reset. If Stop is lost, rely on independent local protection and supervision expiry. Never infer standstill from a lost reply.
- After a timeout or rejection, reset the throttle and explicitly authorize a new offer. Reset preserves the request counter. On process restart restore a durable high-water mark for the same decoder boot before issuing requests. Reserve IDs durably before transmission. The final ID is reserved for Stop. No counter wraps. Replace exhausted endpoints with a fresh confirmed incarnation. Clock rollback blocks ordinary control.
- This is a simulation. Authentication, persistent storage, independent physical protection, a real-time scheduler and electrical behavior remain outside the library.

## Host verification

From the protocol root with Python 3.10+ and a C++17 compiler available as `c++` or `CXX`:

```sh
python3 -B -m unittest discover -s reference -v
SANITIZE=1 python3 -B -m unittest discover -s reference -p test_cpp.py
```

The second command requires AddressSanitizer and UndefinedBehaviorSanitizer support. The host driver independently constructs all thirteen published examples. The Python runner compares both decoders and re-encodes accepted frames, including single-bit changes, truncation, trailing data and boundary values. Some bit changes yield another valid message. Agreement does not establish authenticity or hardware compatibility.

This guide is [CC BY-SA 4.0](../../LICENSES/CC-BY-SA-4.0.txt). The code example is GPL-3.0-only.

## ESP-IDF integration

Set `EXTRA_COMPONENT_DIRS` to include [the ESP-IDF component directory](../esp-idf/railruntime_protocol) before including ESP-IDF's project script. Declare `PRIV_REQUIRES railruntime_protocol` in the consuming component. This builds the two shared source files without the host test drivers. [loopback.hpp](loopback.hpp) provides an optional in-memory packet round trip for boardless tests. It supplies no peer authentication or radio I/O.

## Wireless simulation

[wireless_control.hpp](wireless_control.hpp) adapts the shared endpoints to a [paired wireless session](../../WIRELESS.md). The pairing record must remain alive and unchanged for the lifetime of both endpoints. Call advance during silence. The only output is an integer in memory.

## Discovery diagnostic

[discovery.hpp](discovery.hpp) contains the standalone frame codec and temporary registration logic. [test_discovery.cpp](test_discovery.cpp) uses a fake radio with add and remove operations. The separate [ESP-IDF adapter](../esp-idf/railruntime_discovery) owns Wi-Fi station initialization and the receive queue. See the [diagnostic contract](../../DISCOVERY.md) for limitations.

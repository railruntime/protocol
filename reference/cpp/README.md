# C++17 datagram codec

Build [wire.cpp](wire.cpp) and include [wire.hpp](wire.hpp). These two files implement [draft 1](../../WIRE.md) under [GPL-3.0-only](../LICENSE). They require a C++17 standard library with `std::variant`. The codec uses fixed storage and supports builds with exceptions and RTTI disabled. Keep the host driver `test_wire.cpp` out of firmware builds.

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

## Host verification

From the protocol root with Python 3.10+ and a C++17 compiler available as `c++` or `CXX`:

```sh
python3 -B -m unittest discover -s reference -v
SANITIZE=1 python3 -B -m unittest discover -s reference -p test_cpp.py
```

The second command requires AddressSanitizer and UndefinedBehaviorSanitizer support. The host driver independently constructs all ten published examples. The Python runner compares both decoders and re-encodes accepted frames, including single-bit changes, truncation, trailing data and boundary values. Some bit changes yield another valid message. Agreement does not establish authenticity or hardware compatibility.

This guide is [CC BY-SA 4.0](../../LICENSES/CC-BY-SA-4.0.txt). The code example is GPL-3.0-only.

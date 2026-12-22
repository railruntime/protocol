<!-- SPDX-License-Identifier: Apache-2.0 -->

# ESP-NOW bench discovery · draft 1

This isolated diagnostic is for a decoder and a throttle with no motors attached. It tests whether two radios can find each other and exchange short packets. It does not select a trusted peer, establish a control session or carry motion requests. The [control datagrams](WIRE.md) use a different prefix and are excluded from this image.

## Packet

Use one 21-byte ESP-NOW payload on the station interface, Wi-Fi channel 1. No access point, IP connection, hub, server or mesh is required. Integers are unsigned and big-endian.

| Offset | Bytes | Meaning |
|---|---|---|
| 0 | 2 | ASCII RD (52 44 hex) |
| 2 | 1 | Version 1 |
| 3 | 1 | 1 broadcast beacon, 2 unicast echo |
| 4 | 1 | Sender role, 1 decoder or 2 throttle |
| 5 | 12 | Sender logical ID using the [control ID rules](WIRE.md#common-header) |
| 17 | 4 | Nonzero beacon sequence, echoed unchanged by the recipient |

For example, this decoder beacon advertises ID `77` and sequence 0x01020304.

```text
52 44 01 01 01 37 37 00 00 00 00 00 00 00 00 00 00 01 02 03 04
```

## Registration and expiry

1. Configure distinct local and expected logical IDs. Defaults are `decoder-1` and `throttle-1`. Each device registers the broadcast address and advertises its own ID. The decoder interval is 1000 ms and the throttle interval is 1250 ms. Start at sequence 1 and halt before wrap.
2. Accept only the expected ID and opposite role. On its first valid broadcast, register the source station address as a temporary ESP-NOW peer. An add failure leaves the slot empty. During registration, ignore conflicting addresses and non-increasing sequences.
3. Unicast an echo of each accepted beacon. An echo reports the responder's own ID and role. Count at most one echo of the latest local beacon from the registered source. Never echo an echo or refresh a registration from it.
4. Remove the peer after 5000 ms without a newer accepted beacon. Halt discovery if removal fails. Rebooted peers with low counters can require expiry before rediscovery. Timings are for bench observation only.

The [ESP-IDF adapter](reference/esp-idf/railruntime_discovery/radio.cpp) copies incoming packets to a bounded queue. Busy queues may drop packets. See [Espressif's ESP-NOW guide](https://docs.espressif.com/projects/esp-idf/en/v6.1.1/esp32s3/api-reference/network/esp_now.html) for peer registration and callback constraints.

**Untrusted traffic.** Beacons and echoes are cleartext and unauthenticated. IDs can be copied and a recorded beacon can register again after expiry. A radio address is only a routing hint. Do not turn this entry into a control peer. Authentication, provisioning, durable counters and user confirmation require a separate review.

## Bench checklist

Build each role's optional discovery image using its README. After selecting boards and confirming board-specific settings, use isolated boards without motor drivers or track connections. Record the board revisions, firmware commits, channel and both serial logs.

- Expect each side to report its configured peer and then echoes. Startup may lose the first echo before both peers register.
- Power one board off. The other should report expiry after roughly five seconds. Restore power and check rediscovery.
- Repeat with a mismatched expected ID. That side should reject the other board. No motion session is possible in any case.

Host tests exercise the packet and registration logic with a fake peer table. They cannot establish over-the-air delivery, latency or range.

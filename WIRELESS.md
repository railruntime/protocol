<!-- SPDX-License-Identifier: Apache-2.0 -->

# Wireless simulated control · draft 1

This optional bench profile connects one paired throttle and decoder over encrypted ESP-NOW unicast on channel 1. It uses [direct control](CONTROL.md) with a signed integer in memory as the only motor output. Zero immediately implies simulated standstill. There is no GPIO driver, momentum, current limiting or independent physical watchdog. Keep motors, drivers and track power disconnected.

## Run a bench session

1. Use the [pairing image and wired utility](PAIRING.md) to provision the two boards and verify both directions. A discovery entry cannot be used. Keep the same role and station address on each board.
2. In each firmware checkout, build `test/build.sh esp32s3 wireless` or substitute `esp32c3`. After confirming the board settings, install the wireless images while preserving the same NVS partition. A full erase loses the pairing. An unpaired or faulted endpoint prints `RR OFFLINE` and exits.
3. Open both trusted UART consoles at 115200 baud. Send one lowercase command per line. A console reconnect may reboot the board. Wait for each acknowledgement before the next ordinary request. Use the decoder console to observe simulated output.

| Console | Command | Expected result |
|---|---|---|
| Decoder | `offer` | Authorize the paired throttle once. Output remains inhibited. |
| Throttle | `claim` | Accept the displayed offer. An accepted grant starts at zero. |
| Throttle | `drive 250` | Request forward demand at 250 thousandths. Check the decoder reports 250. |
| Throttle | `fn 0 1`, then `fn 0 0` | Turn the simulated headlight on and off. Use `fn 2 1` for a whistle pulse. |
| Throttle | `keep` | Renew supervision manually with no change to demand. |
| Throttle | `drive 0`, then `drive -250` | Wait for the zero acknowledgement before requesting reverse. |
| Either | `stop` | Decoder stops locally. Throttle cancels pending work and requests Stop over the radio. |
| Decoder | `trip`, then `clear` | Trip inhibits immediately. Clearing it leaves the decoder inhibited. |

The decoder and throttle use separate monotonic clocks. For manual entry the window is ten seconds. Claim and subsequent requests must arrive **before the previous ticket's deadline**. A delayed message does not grant another ten seconds from receipt. Use quick inputs and send `keep` every few seconds during the trial. Nothing renews automatically.

The decoder reports `inhibited`, `trip` and simulated `demand`. The cab reports its offer flag, last acknowledged demand and request state. An uncertain or stale cab cannot issue ordinary updates. An acknowledgement is historical. The [desktop bench](reference/bench/README.md) shows authenticated simulated telemetry separately from the acknowledgement. A local trip can precede the next report. A cab Stop requires a known decoder boot from an offer. No radio packet guarantees immediate stopping.

## Local diagnostic output

The wireless console emits `RR BOOT <decoder|cab> <reset-reason>` at startup using the numeric ESP-IDF 6.1.1 reset reason. A failed identity load or epoch reservation emits `RR STORAGE_ERROR` and stops startup. During normal operation each console prints cumulative counters about every two seconds, for example `RR DIAG decoder tx=12 rx=8 rejected=2 watchdog=1 dropped=0`. The dropped field is reserved for host simulation. The [bench guide](reference/bench/README.md#device-diagnostics) defines the counters. These serial records are local diagnostics only and grant no authority.

## Authenticated telemetry

The decoder attempts a [kind 9 sample](WIRE.md#telemetry) every 500 ms during idle iterations. Console commands and incoming packets take priority. Every sample uses the same authenticated envelope as control messages and carries the current decoder boot, strictly increasing sequence, session, demand, simulated motion, trip state and the eight-bit function mask. Sequence exhaustion stops reporting rather than wrapping.

An authenticated Offer binds the cab to a decoder boot. Until then telemetry is unknown. Reject samples for a different boot or with a duplicate or decreasing sequence. A higher authenticated boot invalidates the previous view and pending control, requiring a new offer. A sample never grants or renews control, confirms a command or clears a local fault.

The cab emits one `RR TEL` line per accepted sample. Kind 9 appends `functions=N` as a decimal mask. Use matching revisions of both firmware images. It reports `RR TEL unknown` after 2000 ms without a fresh sample and retains the sequence high-water mark. The bench independently expires old readings. Receipt age is not a measurement of radio latency. Motion is derived from simulated demand, never a physical sensor.

## Recovery checks

- Stop supplying input. Verify demand falls to zero at the decoder even if the cab is disconnected. After expiry, repeat offer and claim. No previous demand should resume.
- Interrupt a pending command with Stop. A late drive reply must leave the cab stopped or uncertain. If Stop was lost, check that supervision expires without further input.
- Try reversing without zero. The decoder rejects it and cancels the session. Clear any local trip, issue a new offer and claim again.
- Restart either endpoint. The cab must reacquire authority. The decoder starts inhibited. If an offer is lost or a cab restarts mid-session, use local `stop` before making another offer.
- Revoke using the pairing image on each board. Confirm the wireless image no longer starts a session. A change on one device does not erase the other device's keys.

## Authenticated envelope

Each datagram has 126 bytes. The first four are ASCII RW, version 1 and the length of the [inner control datagram](WIRE.md). The next 90 hold that datagram followed by zero padding. The final 32 hold HMAC-SHA-256 over all preceding 94 bytes using the provisioned proof key. The pairing probe uses a distinct prefix and length. Radio encryption uses the saved ESP-NOW peer key. Only accept the expected station address, exact frame size, valid tag, canonical padding, matching logical IDs and a valid inner message. The receiver then checks command authority, tickets and reply correlation separately.

The [combined pairing record](PAIRING.md#power-loss-and-recovery) replaces the separate epoch key. Build both profiles from the same protocol revision. Before starting the radio peer, each device reserves a new nonzero 32-bit epoch in NVS and reads it back. The decoder uses it as its boot identifier. The cab uses it as the upper half of request IDs and reserves the last ID in the range for Stop. A clock or counter fault requires recovery. A previously signed offer can be replayed to a freshly restarted cab. An offer alone cannot start motion, and a new claim requires a matching reply for the new request ID.

## Limits

The simulator polls its watchdog in the application loop. A stalled task or blocked console can delay that check. Never use these timings for physical control. The prototype trusts the local consoles and storage. Erasing, cloning or rolling back NVS can invalidate counter assumptions. Revoke and provision fresh keys after any suspected rollback. Key protection, physical interlocks, real-time scheduling and radio behavior remain unvalidated.

[Host tests](reference/cpp/test_wireless.cpp) exercise both endpoints through the authenticated envelope with OpenSSL. The [ESP-IDF entry point](reference/esp-idf/railruntime_wireless/wireless.cpp) uses PSA Crypto. Record both builds, serial logs and observed deadlines in a future physical bench trial.

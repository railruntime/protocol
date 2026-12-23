<!-- SPDX-License-Identifier: Apache-2.0 -->

# One-to-one pairing diagnostic · draft 1

This experiment binds one decoder and one throttle through a trusted computer and two local serial connections. It runs separately from discovery and locomotive control. It never issues movement authority. Physical operation and security have not been validated.

## Rehearse without boards

Run `python3 -B reference/pair.py rehearse` from the protocol checkout. This exercise uses only Python and in-memory consoles. Follow the prompts to pair two synthetic IDs, inspect simulated verification, revoke one side, diagnose the incomplete relationship and revoke the remaining side. It opens no serial ports. The exercise tests the operator workflow. It simulates radio reports and does not test firmware persistence or physical radio behavior.

## Operator workflow

Build the optional `pairing` image in each firmware repository. Use isolated development boards without motor drivers or track power. Use the configured UART console at 115200 baud and close other serial viewers. In the ESP-IDF Python environment, run these commands from the protocol checkout, substituting the actual console ports.

### Identify and bind

```sh
python reference/pair.py status /dev/ttyUSB0
python reference/pair.py status /dev/ttyUSB1
python reference/pair.py check /dev/ttyUSB0 /dev/ttyUSB1 --unpaired --save-ids pair.json
python reference/pair.py bind /dev/ttyUSB0 /dev/ttyUSB1 --expect-ids pair.json
```

Compare the roles, IDs and station addresses with the intended boards before confirming. The utility reads both records again after confirmation. Each device saves its own binding and reboots. If either save is unconfirmed, inspect both records before proceeding.

Keep the identity file locally. It contains only the logical ID and station address for each role. It contains no keys or verification state. Saving requires a new filename. The file helps detect changed devices even if the operating system swaps port assignments. It cannot establish trust in a device or restore a binding.

### Check after restart

```sh
python reference/pair.py check /dev/ttyUSB0 /dev/ttyUSB1 --expect-ids pair.json
```

The check sends only identity queries. It requires reciprocal peer IDs and a live verification report from both consoles in the same polling round. It polls for up to ten seconds after startup, allowing time for diagnostic probes. A missing peer record, wrong role, changed identity, mismatched peer or missing verification produces a nonzero exit. Use individual status commands to inspect each side. Opening a serial port can reset some boards.

Repeat after power-cycling each device. Observe startup on the console to confirm verification starts false. Disconnect one board and check that verification expires on the remaining board after five seconds. A successful two-port check alone cannot prove reset or expiry behavior.

### Revoke and check identity retention

```sh
python reference/pair.py revoke /dev/ttyUSB0 --expect-ids pair.json
python reference/pair.py revoke /dev/ttyUSB1 --expect-ids pair.json
python reference/pair.py check /dev/ttyUSB0 /dev/ttyUSB1 --unpaired --expect-ids pair.json
```

Each revocation needs local confirmation. Inspect the reported peer as well as the local identity. The final check requires the original devices with empty peer records and no live verification.

The two writes cannot be atomic across devices. If interrupted, inspect each side, revoke any saved binding and repeat the procedure with fresh keys. A storage error halts the diagnostic. Treat any previous key as present until removal is confirmed. Do not reuse a lost device's pairing material.

## Identity and trust

Each board generates a 12-character random logical ID on first use with Wi-Fi enabled. IDs are separate from discovery labels and station addresses. A versioned NVS blob in namespace `rr_pair` stores the ID, role, station address, optional peer and keys. Mismatched hardware, role or malformed records block startup. Revocation preserves the local identity. Erasing NVS removes it.

The [host utility](reference/pair.py) generates fresh random bytes using Python secrets. It sends the binding locally to each device. The first 16 bytes are the ESP-NOW primary key, the next 16 the encrypted unicast peer key, and the remaining 32 an independent HMAC-SHA-256 key. The host prints no keys. No secret is provisioned through discovery or compiled into the image.

**Bench limits.** Local serial access is trusted and can reconfigure the device. Serial provisioning is plaintext. Use only directly attached trusted ports without console recording. This profile does not enable encrypted NVS or secure boot. Physical flash access, cloned records and rollback are outside its protections. Revocation is a logical update, not secure flash erasure. Review storage protection, key rotation, recovery and physical confirmation before deployment.

## Power loss and recovery

The experimental pairing and wireless images must use the same storage revision. Both use one 111-byte NVS value at `rr_pair/identity`. The first 103 bytes hold the version 1 pairing record. A little-endian 32-bit epoch follows, then a little-endian CRC-32/ISO-HDLC over the preceding 107 bytes. This detects accidental corruption. A valid older snapshot can still pass the checksum.

The previous 103-byte blob and separate epoch are **incompatible**. Startup rejects the old blob because the device cannot infer a safe counter from the pairing record alone. Use freshly provisioned test devices with matching images. There is no automatic migration or erase. If the entire value is absent, startup generates an unpaired identity without retaining any old keys.

Every update writes the complete value, commits and reads it back before reporting success. A wireless boot must reserve a new epoch before enabling peer communication. Rebinding retains the counter. Exhaustion blocks wireless startup. Storage errors halt the operation.

An interruption before confirmation can leave either complete record. A lost acknowledgement of revocation is inconclusive. Keep both devices isolated, inspect both bindings after restart, repeat any unconfirmed revocation and provision fresh keys before resuming. Never restore an old flash snapshot to recover a counter.

The [host tests](reference/cpp/test_storage.cpp) reconstruct each endpoint from simulated durable bytes. They cover failed writes, commit errors with either outcome, failed and mismatched readback, single-bit damage, partial counter updates, exhaustion and old command replay. The model assumes a successful commit is durable. It does not model flash wear, actual NVS recovery or brownout timing.

## Diagnostic exchange

Both endpoints use encrypted ESP-NOW unicast on channel 1 with the bound station address. The [adapter](reference/esp-idf/railruntime_pairing/bench.cpp) uses ESP-IDF's PSA Crypto implementation. The additional application proof checks possession of the independent pairing key. See [ESP-NOW security](https://docs.espressif.com/projects/esp-idf/en/v6.1.1/esp32s3/api-reference/network/esp_now.html) and [NVS storage](https://docs.espressif.com/projects/esp-idf/en/v6.1.1/esp32s3/api-reference/storage/nvs_flash.html).

| Byte offset | Length | Field |
|---|---|---|
| 0 | 2 | ASCII RP |
| 2 | 1 | Version 1 |
| 3 | 1 | Challenge 1 or response 2 |
| 4 | 12 | Sender ID |
| 16 | 12 | Recipient ID |
| 28 | 16 | Fresh random challenge or echoed challenge |
| 44 | 32 | HMAC-SHA-256 covering bytes 0–43 |

Only an exact-length authenticated message from the configured peer is eligible. A challenge elicits a response with IDs reversed. Only a matching response to the current unused challenge received in less than two seconds marks the peer verified. Verification expires five seconds after the last accepted response and is never persisted. The decoder probes every 2000 ms and the throttle every 2300 ms. These are diagnostic intervals only. A verified probe never authenticates a separate control packet.

## Remaining evidence

Host tests use an in-memory store and OpenSSL. Cross-compilation exercises the ESP-IDF build. Still required are on-device NVS, serial and radio checks, power interruption during writes, measured timing and independent review before considering a control transport.

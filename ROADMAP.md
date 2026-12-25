# Shared communication roadmap

## Now
Rehearse [virtual handheld transfers](reference/bench/README.md#linked-virtual-handheld) on the local bench. Physical multi-peer enrollment remains open.

Verify the [USB input profile](HANDHELD_INPUTS.md) across power loss on a real throttle.

Exercise the [local hub process](HUB_PEER.md) across a lost reply and a fresh pairing. Define sample age and hardware replacement rules before remote enrollment.

Compare the [turnout trace](TURNOUT.md) with Dispatcher before choosing a transport. Review session identity and delayed samples.

Exercise the [RFID passage draft](RFID.md) with simulated repeated, unknown and missed tags. Physical reader transport remains open.
Web-enabled benches support a bounded [offline journal](reference/bench/README.md#offline-journal). Test storage limits and power loss separately before any embedded implementation.


The standalone host suite exports v2 evidence with stable check IDs, settings and executable fingerprints and an independent speed reference. Keep the server importer and suite revision aligned when changing coverage.

Web-enabled host simulators now confirm a complete single-locomotive configuration. Exercise calibration changes during control and confirm that handoff waits for simulated standstill. On-board provisioning remains open.

Run [simulated commissioning](reference/bench/README.md#commission-a-simulated-locomotive) for individual roster entries. Physical direction, speed and stopping checks remain pending board tests.

Both diagnostic images report their [firmware revisions](FIRMWARE.md). Verify the console output and update workflow on isolated boards.

Review the [standalone control draft](CONTROL.md) against the [acceptance scenarios](STANDALONE.md). The host model exercises authorization, direction changes, loss, reboot and stop handling without a server or hub.

The [wire draft](WIRE.md) has Python and [C++17](reference/cpp/README.md) codecs for commands, offers, replies and telemetry. Keep published vectors synchronized with both implementations.

The C++ decoder and throttle now exercise S1–S9 through serialized packets. The host checks include late replies, independent watchdog expiry, direction feedback and local trips.

The [discovery diagnostic](DISCOVERY.md) is isolated from control. Host tests cover packet parsing, registration, conflicts and expiry.

The [pairing diagnostic](PAIRING.md) exercises wired provisioning, persistent identity and authenticated liveness. It grants no control rights. The [board-free rehearsal](PAIRING.md#rehearse-without-boards) covers first setup and interrupted revocation. The host utility checks both peer records and compares identities across restarts. Physical verification remains open.

The [wireless simulation](WIRELESS.md) combines the control model and saved pairing. Host checks cover authenticated packet exchange and local inhibition.

The [virtual handheld](reference/bench/README.md#virtual-handheld) shares the C++ panel with the throttle simulation. Its menus support paired decoder claims, function banks, diagnostics and speed steps. Physical input and display tests remain open.
The standalone bench supports up to four simulated pairings with explicit release and claim. Define per-decoder server identities and persistent pairing storage before extending switching to connected benches or devices.
Roster snapshots now supply per-slot identity, simulated output profiles and speed limits and optional simulated acceleration and braking. Optional read-only refresh applies whole fleets after release and caches settings locally. Persistent on-board pairing remains open.
Saved consists support group commands, reversed units, trim and independent simulated watchdogs. Validate physical speed matching and radio timing before attempting coupled operation.
Roster simulations apply per-unit speed curves and directional calibration before momentum. Motor characterization remains open.

The [desktop bench](reference/bench/README.md) compares local decoder state, acknowledgements and verified telemetry in host or USB mode.
Host tests inject selective loss, delayed packets and corrupted frames and check watchdog expiry and recovery without physical outputs.
The [seeded stress test](reference/bench/README.md#randomized-radio-stress-test) combines loss, duplication, reordering and endpoint reboots with checks for stale commands after recovery.

The [storage tests](PAIRING.md#power-loss-and-recovery) exercise interrupted updates and reboot recovery against the same storage logic used by both ESP-IDF profiles.

The [diagnostics panel](reference/bench/README.md#device-diagnostics) records boot causes, communication counters and startup faults in desktop traces.

A signed loopback observation endpoint lets a local server monitor the simulated bench without receiving control privileges.

The [host handoff model](reference/bench/README.md#browser-control-and-handoff) uses separate simulated handheld and gateway identities. Exercise targeted browser and handheld transfers. [Rehearse local handheld revocation](reference/bench/README.md#simulated-handheld-revocation) on the desktop bridge. Multi-peer radio enrollment, revocation and physical stop testing remain open.

Set function requests and extended telemetry synchronize eight simulated outputs. Host profile synchronization supports per-slot names, enablement, independent pulse timing and simulated output routing with directional, flashing, alternating and dimmed lighting. Review persistent provisioning before hardware integration.

## Next

- Compare wired reset reasons and counters with observed resets, dropped traffic and storage failures on isolated boards.

- Verify pairing and revocation across power cycles, interrupted writes and console resets on isolated boards. Review key storage and provisioning and test both ends of the wireless simulation without motor hardware.

- Replay vectors on target and run the discovery checklist on isolated boards. Keep diagnostic peer records separate from future authenticated control.
- Collect traces from both physical consoles. Check telemetry expiry, reboot and recovery after a lost acknowledgement.
- Review stop authority, local reset, identity provisioning, counter persistence and compatibility before choosing a wire format.
- Measure round-trip latency and loss on two isolated ESP32 development boards with no motors attached. Use evidence to choose supervision timing and evaluate the single-outstanding-request constraint.

## Later

Coordinate decoder and throttle firmware against the reviewed contract. Keep physical motion gated on independent motor, fault and power-cutoff validation. Revisit hub and server integration after standalone control.

[Current ecosystem priorities](https://github.com/railruntime/architecture/blob/main/ROADMAP.md)

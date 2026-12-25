# RailRuntime — Shared communication

Read the [handheld input settings contract](HANDHELD_INPUTS.md) for local USB configuration.

Define transport-independent device contracts. ESP-NOW is a first candidate without assumed mesh routing. Keep logical device IDs independent of radio addresses.
See the [turnout feedback rehearsal](TURNOUT.md) for a simulated route request, independent position feedback and block detection.
Try the [local hub process](HUB_PEER.md) for a complete snapshot exchange with Dispatcher.
Enable the optional [offline journal](reference/bench/README.md#offline-journal) to recover host simulator history after a server outage.


See [firmware identification](FIRMWARE.md) for the pairing and wireless diagnostic version report.

The [desktop bench](reference/bench/README.md#browser-control-and-handoff) supports separate simulated handheld and web gateway peers, targeted transfers and independent stop requests. Physical pairing remains single-peer.
See the [linked virtual handheld](reference/bench/README.md#linked-virtual-handheld) for local control of the same running simulators.

See the [simulated RFID passage format](RFID.md) for board-free checkpoint observations.

## Rehearse device setup

Run `python3 -B reference/pair.py rehearse` to practice pairing, checking identities and recovering from a partial revocation without boards. The [wired setup guide](PAIRING.md#operator-workflow) covers saving a local identity file and checking both consoles after reboot.

## Try the desktop bench

Run `python3 -B reference/bench/app.py` to test a simulated locomotive from your browser. Use Python 3.10+, a C++17 compiler and OpenSSL development files. The [bench guide](reference/bench/README.md) covers selective command, reply and telemetry loss, trace export and connecting two serial consoles.

Select [Handheld](reference/bench/README.md#virtual-handheld) to exercise the virtual rotary encoder, on-screen menus, direction switch, function keys and stop button.
Use `python3 -B reference/bench/app.py --fleet 3` to [release and switch simulated locomotives](reference/bench/README.md#switch-simulated-locomotives) on one standalone handheld.
[Load a server roster snapshot](reference/bench/README.md#use-a-roster-snapshot) with `--roster handheld.json` to exercise saved functions offline. Compare [simulated speed and momentum](reference/bench/README.md#simulated-speed-and-momentum) with reported demand.
Add [automatic roster refresh](reference/bench/README.md#automatic-roster-refresh) with `--sync` to cache confirmed changes for offline restarts.
[Drive a saved consist](reference/bench/README.md#drive-a-saved-consist) and test independent radio failures on two to four simulated decoders.
Use [host profile synchronization](reference/bench/README.md#host-profile-synchronization) to apply the same locomotive functions, performance and calibration to both controllers on a web-enabled bench.
[Match simulated locomotive speeds](reference/bench/README.md#speed-matching) with individual curves and direction compensation.
[Commission a simulated locomotive](reference/bench/README.md#commission-a-simulated-locomotive) and save a v2 JSON report with named checks, build and settings fingerprints, and independently calculated speed expectations.

Use [device diagnostics](reference/bench/README.md#device-diagnostics) to review reset causes, watchdog stops, frame counters and storage failures.

The [randomized radio stress test](reference/bench/README.md#randomized-radio-stress-test) runs 2,000 seeded sessions in the host suite. Replay individual failures without boards.

See [power loss and recovery](PAIRING.md#power-loss-and-recovery) before combining pairing and wireless images. The experimental storage format has changed.

The [optional observation endpoint](reference/bench/README.md#optional-server-observation) feeds the native server monitor in host simulation mode.

[Browser control and handoff](reference/bench/README.md#browser-control-and-handoff) are opt-in and limited to the host simulator.

[Locomotive functions](reference/bench/README.md#locomotive-functions) use decoder-reported state on both operator interfaces. Web-enabled host benches synchronize customized locomotive profiles including output assignments and decoder-timed lighting effects.

## Status

[Direct locomotive control](CONTROL.md) is a draft with a [host simulation](reference/README.md). The [binary packet draft](WIRE.md) includes [thirteen interoperability vectors](vectors.json) for independent implementations. The [portable C++17 codec](reference/cpp/README.md) shares fixtures with Python. The [C++ control model](reference/cpp/README.md#standalone-control) runs both endpoints without a hub or server. Run the host tests from this directory with Python 3.10+ and a C++17 compiler with OpenSSL development files (libssl-dev on Ubuntu).

```sh
python3 -B -m unittest discover -s reference -v
```

The [ESP-NOW discovery diagnostic](DISCOVERY.md) has a separate packet format and volatile peer table. Neither radio operation nor hardware behavior has been validated.

[Component roadmap](ROADMAP.md) · [System proposal](https://github.com/railruntime/architecture/blob/main/SYSTEM_CONTEXT.md) · [Contributing](https://github.com/railruntime/.github/blob/main/CONTRIBUTING.md)

Start with the [standalone exchange and acceptance cases](STANDALONE.md) for the first throttle and decoder review.

[Wired pairing and authenticated probes](PAIRING.md) are a separate diagnostic. The setup utility needs pySerial from the ESP-IDF environment.

[Wireless simulated control](WIRELESS.md) uses the stored binding and authenticates every offer, command and reply. This separate image has no physical motor output.

## License

[![License: Apache-2.0](https://img.shields.io/badge/license-Apache--2.0-blue.svg)](LICENSE)

Protocol specifications, message definitions, schemas, interoperability vectors and [standalone scenarios](STANDALONE.md) are licensed under [Apache-2.0](LICENSE). Put executable examples and reference implementations under [reference/](reference/README.md), where code is [GPL-3.0-only](reference/LICENSE). Implementers can work directly from the specification without using that code. Identify new normative Markdown specifications with an Apache-2.0 SPDX header.

General documentation, including this README, is [CC BY-SA 4.0](LICENSES/CC-BY-SA-4.0.txt). Third-party materials retain their own terms. See the [brand policy](https://github.com/railruntime/branding/blob/main/BRAND_USAGE.md) for names and marks.

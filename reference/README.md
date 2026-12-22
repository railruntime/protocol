# Standalone control simulation

Run from the protocol repository root with Python 3.10+ and a C++17 compiler with OpenSSL headers and libcrypto. The [C++ guide](cpp/README.md) covers integration and sanitizer checks.

```sh
python3 -B -m unittest discover -s reference -v
```

Use the [desktop bench](bench/README.md) to run both endpoints interactively and export diagnostic traces.

[control.py](control.py) models the decoder and handheld throttle in [draft 1](../CONTROL.md). [test_control.py](test_control.py) injects delivery, loss, reordering, identity mismatches and resets. Tests S1–S9 follow the [acceptance cases](../STANDALONE.md). The fixture uses decoder 77, provisioned peers A and B, a ten-tick window and an explicit initial standstill observation.

[wire.py](wire.py) implements the [datagram draft](../WIRE.md). [test_wire.py](test_wire.py) exercises serialized commands and replies, malformed frames, acknowledgement correlation and telemetry expiry. The monitor is separate from the command display. The harness supplies offers directly and tests Offer encoding separately.

The [C++ endpoints](cpp/README.md#standalone-control) run their own S1–S9 scenarios through the wire codec. They also exercise throttle expiry, finite counters and permission checks. The Python model uses unbounded integers and does not implement the C++ throttle timer.

Advance the decoder clock during silence. The harness supplies trusted identity, standstill and fault inputs. All provisioned peers can request a stop. The throttle display describes command acknowledgement only. It has no telemetry freshness timer yet. The decoder boot counter survives simulated reboot within one instance only. Restarting Python starts a new simulation.

No physical output, radio, persistent identity, authentication or real-time scheduling is implemented. Never use this model to drive a motor.

Executable code and tests here are [GPL-3.0-only](LICENSE). This README is [CC BY-SA 4.0](../LICENSES/CC-BY-SA-4.0.txt).

See [pairing](../PAIRING.md) for operator approval, recovery and limitations of the separate diagnostic.

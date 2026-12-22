# Shared communication roadmap

## Now

Review the [standalone control draft](CONTROL.md) against the [acceptance scenarios](STANDALONE.md). The host model exercises authorization, direction changes, loss, reboot and stop handling without a server or hub.

Review the [wire draft](WIRE.md) and replay its vectors in an independent implementation. The Python codec covers commands, offers, replies and telemetry.

## Next

- Extend receipt-time telemetry expiry to the throttle UI and recovery after a lost acknowledgement. Record traces from both endpoints.
- Review stop authority, local reset, identity provisioning, counter persistence and compatibility before choosing a wire format.
- Measure round-trip latency and loss on two isolated ESP32 development boards with no motors attached. Use evidence to choose supervision timing and evaluate the single-outstanding-request constraint.

## Later

Coordinate decoder and throttle firmware against the reviewed contract. Keep physical motion gated on independent motor, fault and power-cutoff validation. Revisit hub and server integration after standalone control.

[Current ecosystem priorities](https://github.com/railruntime/architecture/blob/main/ROADMAP.md)

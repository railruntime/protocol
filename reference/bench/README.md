# RailRuntime control bench

Run the local desktop interface from the protocol repository. The launcher opens a browser at [127.0.0.1:8765](http://127.0.0.1:8765). It requires no RailRuntime server, database, internet connection or browser extension.

## Without boards

Use Python 3.10+, a C++17 compiler and OpenSSL development headers and libcrypto. On Ubuntu these are provided by python3, g++ and libssl-dev.

```sh
python3 -B reference/bench/app.py
```

The launcher builds a temporary host process using the actual C++ cab, decoder, codec and authenticated envelope. Both endpoints use synthetic identities and test keys. A tick advances the model even if no browser is open. It never renews control automatically. The in-memory link models selective packet loss or complete interruption, without real radio timing or packet contention.

1. Choose **Offer control**, then **Claim**. The offer establishes which decoder boot the cab will observe. The graph starts after the next sample.
2. Set a target and press **Apply**. Compare the throttle acknowledgement, verified telemetry and the direct decoder console. A positive value is forward. **Zero** sets the slider to zero. Press **Apply 0%** before changing direction.
3. Press **Keep alive** every few seconds to continue. Stop sending commands to exercise the ten-second watchdog. The previous ticket bounds the deadline. A late keepalive does not guarantee another ten seconds.
4. Under **Simulated radio**, select **Interrupt all traffic**. Within two seconds without new reports, demand and motion in the telemetry panel become unknown. **Emergency stop** sends a wireless request which can be lost. **Local stop** acts through the independent decoder console. Select **Normal delivery** and compare readings.
5. Select **Trip fault**, then **Clear fault**. Issue a new offer and claim. Clearing the trip cannot restore motion.
6. **Save trace** exports JSON with the latest snapshot, up to 100 recent events and 30 seconds of demand samples, including their ages and decoder boots. This is a rolling view. The log records requests separately from observations.

## Reproduce a communication failure

Start each run with a fresh offer, claim and 30% demand. Change the radio mode after the throttle confirms the drive. The selected mode persists until changed. Dropped packets are discarded permanently. Save a trace to capture mode changes and endpoint observations.

| Mode | Try | Expected observation |
| --- | --- | --- |
| Drop commands | Press Emergency stop | The request is lost. Telemetry still shows demand until local stop or watchdog expiry. |
| Drop replies | Apply 50% | Local demand changes and the next report shows 50%. The throttle remains uncertain. Offers still pass. |
| Drop telemetry | Wait two seconds, then apply 50% | The sample expires. The command can still be acknowledged. |
| Interrupt all traffic | Wait for the watchdog, then restore delivery | The decoder inhibits locally. Recovery requires another offer, claim and explicit drive. |

The ten-second window is for manual simulation only. Run `python3 -B -m unittest discover -s reference -p test_cpp.py` from the protocol root for deterministic checks using the same link with explicit timestamps. These include a delayed drive at the watchdog deadline and stale commands after a local stop or trip. This does not model RF timing, braking distance or actual motor feedback.

## With two boards

First follow the [wireless simulation guide](../../WIRELESS.md). Both boards must have the matching wireless firmware, a saved pairing and **no motors attached**. Use the ESP-IDF Python environment with pySerial and substitute the actual UART console paths. Close other serial monitors first.

```sh
python reference/bench/app.py --decoder /dev/ttyUSB0 --throttle /dev/ttyUSB1
```

USB mode connects to both boards at 115200 baud. Opening a port may reset a device. The decoder console is local to that device. The throttle console reports radio samples after verifying them. The browser trusts these wired consoles and never receives the pairing keys. A verified sample means the throttle accepted the signed packet. The motion value is simulated and the age is measured from desktop receipt. A new process has no prior sequence history. Restart the launcher after changing boards or pairing records.

Each serial source goes offline after four seconds without status, or when the reader disconnects. Stop and restart the launcher after disconnecting a cable. There is no fallback to simulated data. The radio interruption control is only available in host mode.

## Local access

Use `--no-browser` to start without opening a tab or `--port 8766` to select another loopback port. Use the exact numeric loopback URL printed at launch. Closing the browser does not stop the process. Use Local stop, verify the decoder is inhibited and press Ctrl+C in the launcher terminal to exit.

This diagnostic has no login and assumes a trusted workstation. Any local process with access to it can operate the bench. Do not forward the port or expose it to a network. The web interface is not a physical emergency stop.

The guide is [CC BY-SA 4.0](../../LICENSES/CC-BY-SA-4.0.txt). Application sources are [GPL-3.0-only](../LICENSE).

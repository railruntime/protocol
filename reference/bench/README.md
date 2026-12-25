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

## Virtual handheld

In host simulation select **Handheld** in the Throttle header. Choose **Offer control** and **Claim**. The slider and handheld share a cab and ownership. Switching the view issues no command. USB consoles retain the slider interface.

- Drag the dial up or down and release to send one relative adjustment. Each detent defaults to 2.5 percentage points. The plus and minus buttons and arrow keys on the focused dial step once. **Zero** and the Home key request zero immediately.
- Select **FWD** or **REV**. Switching direction under demand first requests zero. Wait for acknowledged zero and simulated standstill, then turn again to move. The simulated decoder checks standstill independently.
- **ACK** is acknowledged demand. **DECODER** is the latest fresh telemetry. A dash means unknown. Function lamps use decoder reports and follow the synchronized profile when available.
- Use **Keep alive** for manual supervision. Dial previews and display refreshes never renew control. **Emergency stop** requests a radio stop even when another controller owns the cab. If the radio fails, use **Local stop** in the decoder console.

### Handheld menu

Press **Menu** or tap the dial. Turn the dial or use − and + to highlight a row. Press the dial or **Select** to choose it. **Back** goes up one level and **Drive** exits. On a focused dial use the arrows, Enter and Escape.

- **Locomotive** shows one paired decoder by default. After **Offer control**, wait for OFFER and select the decoder to claim. Use fleet mode below to practice switching.
- **Functions** scrolls through F0–F7 in two banks. Select to toggle or trigger a pulse. Disabled slots and unknown telemetry cannot trigger a function.
- **Device status** shows the simulated link and telemetry on one page and decoder counters on the next.
- **Speed step** sets 2.5%, 5% or 10% per detent until simulator restart. Back cancels an unconfirmed change.

Opening a menu leaves demand unchanged. Navigation never renews supervision. Zero, manual keepalive and emergency stop remain available during navigation under the usual control rules. Wait for each selection to appear before continuing. The [C++ menu](../cpp/menu.hpp) uses a screen revision alongside the control revision to reject stale input. These messages stay on the host.

### Use a roster snapshot

In RailRuntime Server open **Devices → Handheld**, select one to four in-service locomotives in slot order and download **handheld.json**. Run this from the protocol checkout with the file path on your computer.

```sh
python3 -B reference/bench/app.py --roster /path/to/handheld.json
```

The file replaces the numeric `--fleet` option. The simulator assigns one synthetic pairing to each entry. The cab shows the reporting mark, road number and classification. Each decoder starts with its own function labels, enabled slots, pulse timing, output routing and effects. Restarting the simulator keeps these settings. The speed model uses the same saved performance settings as the layout throttle.

The versioned `railruntime.handheld.v1` JSON document contains a `locomotives` array with unique equipment IDs. No pairing secrets, motion authority or active functions are transferred. By default there is no ongoing server connection. Download again after changes or enable refresh below.

### Commission a simulated locomotive

1. Open **Commissioning** in the standalone host bench. Select a locomotive and choose **Run checks**. A separate process uses a copy of its settings with synthetic paired endpoints and an accelerated clock. You can also use the default simulator without a roster. USB and web-control sessions exclude this tool.
2. Expand **Pairing** to review the authenticated claim and telemetry exchange. The fixture starts paired. Use the [pairing rehearsal](../../PAIRING.md#operator-workflow) to exercise provisioning separately.
3. **Functions** checks enabled slots against initial channel brightness, function telemetry and release or pulse expiry. Disabled commands must be rejected. Inspect ongoing flash and alternate patterns manually.
4. **Direction** checks forward, braking to zero and reverse. **Speed calibration** compares settled simulated speed with the configured model at 1% and quarter steps up to the cap in each direction. Consist trim and orientation are excluded. To change the curve, use **Devices → Speed matching** and reload the settings.
5. **Safety** exercises cab stop, local stop, trip recovery and watchdog expiry after a dropped stop. Failed sections open automatically. Save the JSON report before changing selection or refreshing the roster. It contains the locomotive settings, UTC timestamp and observations. No result changes service status.

#### Commissioning report v2

Use a matching server version for imports. The host writes `railruntime.simulated-commissioning.v2`, suite `host-2`, wire version 1, the SHA-256 of the compiled simulator (`simulatorId`) and a settings digest (`configurationId`). The latter hashes compact UTF-8 JSON of profile, performance and optional calibration with recursively sorted keys. Escape U+2028 and U+2029. Labels are included. Roster names and consist mounting are excluded. These values identify inputs and builds, without authenticating the report.

A failed `pairing.claim` ends the run. Successful claims require `function.f0` through `function.f7`, `direction.sequence`, `safety.cab_stop`, `safety.local_stop`, `safety.trip_clear`, `safety.watchdog` and one `speed.N` check per signed demand in tenths of a percent. Start at 10, then 250, 500, 750 and 1000, clipping at the configured maximum and stopping there. Each speed check records signed integer `actual` and `expected` in the same units.

With momentum enabled the C++ runner advances 100 simulated seconds with periodic heartbeats. This allows the slowest supported ramp to settle. The Python launcher independently interpolates using exact fractions and rounds half away from zero before applying the floor and cap. Neither the settling interval nor the reference calculation uses the decoder’s target function.

These checks cover the host model only. Verify motor direction, speed, output wiring and stopping on isolated hardware before operating on track.

### Drive a saved consist

1. In the server’s **Consists** editor, save two to four in-service locomotives with their orientation and trim. Unpowered cars may appear anywhere. In **Devices → Handheld → Control mode**, choose that consist and download **handheld.json**.
2. Launch `python3 -B reference/bench/app.py --roster /path/to/handheld.json`. The optional `--sync` flag works with a saved consist. Choose **Offer all** and **Claim all**, or claim from **Handheld → Menu → Consist**. The group needs a confirmed session on every decoder. Individual switching uses a separate fleet export.
3. Use the slider or dial. The panel target is the consist command. Each row shows local signed demand and speed, orientation, trim, inhibition and telemetry freshness. The graph and function controls belong to the first locomotive. Use **Keep alive** to supervise every unit. Function commands only reach the lead.
4. Request zero and wait for every speed to reach zero before reversing or selecting **Release all** in the menu. Emergency stop sends a separate Stop to every unit regardless of speed.

The [host coordinator](consist.hpp) scales each demand by 100% plus trim (−20% through +20%), rounds to the nearest tenth of a percentage point and flips the sign for reversed units. The group limit respects every locomotive’s maximum. For example, +20% becomes −23% with +15% trim and reversed mounting. Each unit runs its own acceleration and braking profile. This simulation does not model couplers, wheel slip or load sharing.

**Test a partial stop.** With low simulated demand, select **Drop commands** on the trailing unit and request Emergency stop. Check each local speed. A lost command can leave a unit moving until its independent watchdog expires. Use **Local stop all** to inhibit every decoder directly, restore normal delivery and make a fresh offer. This local simulator shortcut has no physical equivalent built into the handheld.

Missing acknowledgements, stale telemetry, a trip or loss of a session trigger a group stop request and lock out further control until local recovery. This is coordinated best effort over independent simulated radios. No group packet, physical pairing or server-side motion authority is created.

A `railruntime.consist.v1` document contains a consist ID and name, the ordered powered units and their per-unit `reversed` and `trim` settings. Refresh reads the same consist ID and exact powered-unit order. Changed settings wait for release. Re-export after adding, removing or reordering locomotives.

### Speed matching

In **Devices → Speed matching** on the server, tune a locomotive or compare a saved consist. Save the selected unit and release the synced group, or download a fresh roster. With no calibration the response is linear. A calibrated file needs a launcher with speed matching support. Older launchers may ignore the extra field.

The optional per-locomotive `calibration` object contains four integer `curve` outputs (1–100, nondecreasing), `minimum` (0–25), and `forward` and `reverse` gains (−20 through +20). All are percentages of full scale except direction adjustments, which are relative percentages. The curve starts at zero and interpolates linearly between values at 25, 50, 75 and 100 percent demand.

The simulator applies consist trim and mounting orientation first. It maps the resulting unit demand through the curve, applies the direction gain and rounds to a tenth of a percentage point. A nonzero target has a floor of at least 0.1% and the configured minimum, capped by that locomotive’s maximum. Zero always maps to zero. Momentum ramps toward this target, so braking can pass below the minimum. A safety stop clears speed immediately when delivered.

The speed graph is simulated. These values do not specify PWM, motor voltage or a measured safe operating range.

### Simulated speed and momentum

In roster mode the slider and dial stop at the selected locomotive’s maximum in either direction. The simulated decoder independently caps speed. With momentum enabled, acceleration and braking are percentage points of full speed per second. For example, with linear calibration, a 40% maximum, 10%/s acceleration and 20%/s braking, reaching full permitted speed takes four seconds and braking to zero takes two. Turning momentum off makes ordinary speed changes immediate.

The orange trace is authenticated logical demand. The teal trace and **SIM SPEED** show the local [motion model](../cpp/performance.hpp), sampled separately from radio telemetry. Local speed remains visible during radio loss. Reported motion is the last radio observation and can lag. Neither trace measures physical movement. Trace exports include the local speed history under `speeds`.

- Request **Zero** for normal braking. Wait for zero speed before reversing or releasing the locomotive. Selecting the opposite direction under demand requests zero first. A fresh input is needed after standstill.
- Local stop, a delivered emergency stop, a fault trip or watchdog expiry immediately clears simulated speed. Braking and display updates never extend the watchdog. A radio stop can still be lost.
- Profiles load at startup and after a confirmed roster refresh. Numeric fleets, single monitoring benches and USB simulations keep direct response by default.

### Automatic roster refresh

Start with a trusted export from **Devices → Handheld**. Keep it in a writable private directory. Set the same dedicated `RAILRUNTIME_HANDHELD_KEY` on both the server and launcher. Generate it once with `openssl rand -hex 32` and store it outside the repositories. Restart the server after changing the key.

```sh
python3 -B reference/bench/app.py --roster /path/to/handheld.json --sync http://127.0.0.1:8080
```

For another machine use a trusted HTTPS origin such as `https://rail.example.org` or an SSH tunnel to loopback. HTTP accepts only localhost, 127.0.0.1 and ::1. The launcher connects directly, verifies HTTPS certificates and never follows redirects. The origin comes from the command line. The file cannot select a destination.

Every five seconds the launcher checks the exported IDs in dial order. A different order, missing slot or malformed profile cannot replace the current lineup. Return demand to zero and release control to apply changes. Outstanding offers, unresolved releases, uncertain commands and trips can defer the batch. All simulated decoders must be inhibited. The display updates after the simulator accepts the complete batch and advances the selection generation. Polls cannot claim or renew control.

- A successful refresh atomically saves a private `handheld.json.<hash>.cache` beside the export. The hash ties the cache to the origin and starting roster. Use the same command when offline. The original export remains the fallback for a missing or invalid cache.
- If the server reports a fleet conflict (HTTP 409), new offers and claims pause across the fleet until the server accepts it again. This pause is saved with the cache. Stop and release remain available. Check service status or export a revised lineup if a locomotive was removed.
- Network and authentication failures leave the existing profiles available. Offline operation cannot detect recent service changes. Check the status under the locomotive name. A cache write error means the new state may be lost after restart.

This option is for standalone host simulation. It reads roster settings only. A monitored web-control bench uses separate device credentials and a single decoder.

### Switch simulated locomotives

Run `python3 -B reference/bench/app.py --fleet 3` from the protocol checkout. Choose two to four synthetic pairings. The handheld, slider, decoder console and radio fault controls all follow the selected locomotive shown in the cab header.

1. While driving, press **Zero** and wait for acknowledged zero and simulated standstill. Open **Menu → Locomotive** and press **Select** on **Release**. The simulator checks both acknowledged demand and simulated motor demand before requesting Stop.
2. Wait for **Selected**. A lost release command or reply locks switching and new offers until **Local stop**. Restore the link as needed. An outstanding offer also locks switching until it expires or is stopped locally.
3. Highlight another row marked **Choose** and press **Select**. This changes the paired target without claiming it. Check the cab header, press **Offer control**, wait for **Claim** and press the dial. Each new session starts at zero.

The [fleet model](fleet.hpp) keeps independent pairing records, decoder state, radio faults and counters in memory. The dial step belongs to the handheld. Changing targets clears the displayed telemetry history and slider target. A selection number accompanies commands so delayed requests cannot operate a newly selected target. Restarting the simulator restarts the entire fleet.

Fleet mode is standalone. USB and keyed server monitoring retain one decoder per bench so switching cannot publish another locomotive’s data under the same server identity. This exercise uses preconfigured peers. Discovery, persistent multi-peer storage and physical switching remain open.

The [shared C++ panel](../cpp/handheld.hpp) handles dial events, claim, function buttons, manual renewal and stop. The host adapter turns clicks into momentary presses. Each turn carries the observed control revision. A stale gesture, unconfirmed session or different owner cannot adjust demand. The OLED-style display reads cab state after simulated radio delivery. This does not test physical encoder bounce, screen timing or motor behavior.

## Locomotive functions

The owner can switch the headlight, bell, cab light, smoke, engine sound and two accessory slots, or press Whistle for a one-second pulse. These are simulated outputs only. This [standalone mapping](../../WIRE.md#set-function) also applies in USB mode. A bound host simulator with `--web-control` receives the roster profile from the server. In the server’s Decoder bench, open **Edit function profile** to change labels, enabled slots, pulse durations and simulated OUT 1–8 assignments. Toggle and pulse modes are configurable for all eight slots. The desktop and web controls display the same verified decoder sample. On host command delivery the simulator also samples immediately. Serial builds use periodic reports. A brief pulse may be missed between observations.

An expired or older-format reading shows unknown rather than off. If a reply goes missing, the display can show an active output while command authority is uncertain. Stop locally if necessary. Applying zero drive alone keeps functions on. A successful stop, handoff, watchdog expiry, trip or restart clears the mask.

## Reproduce a communication failure

Start each run with a fresh offer, claim and 30% demand. Change the radio mode after the throttle confirms the drive. The selected mode persists until changed. Dropped packets are discarded permanently. Save a trace to capture mode changes and endpoint observations.

| Mode | Try | Expected observation |
| --- | --- | --- |
| Drop commands | Press Emergency stop | The request is lost. Telemetry still shows demand until local stop or watchdog expiry. |
| Drop replies | Apply 50% | Local demand changes and the next report shows 50%. The throttle remains uncertain. Offers still pass. |
| Drop telemetry | Wait two seconds, then apply 50% | The sample expires. The command can still be acknowledged. |
| Interrupt all traffic | Wait for the watchdog, then restore delivery | The decoder inhibits locally. Recovery requires another offer, claim and explicit drive. |

The ten-second window is for manual simulation only. Run `python3 -B -m unittest discover -s reference -p test_cpp.py` from the protocol root for deterministic checks using the same link with explicit timestamps. These include a delayed drive at the watchdog deadline and stale commands after a local stop or trip. This does not model RF timing, braking distance or actual motor feedback.

## Randomized radio stress test

The standard host suite runs 2,000 repeatable sessions with seeds 1 through 2,000. For a longer run or a single replay, build from the protocol root with the same prerequisites as the desktop bench.

```sh
c++ -std=c++17 -O2 reference/bench/stress.cpp reference/cpp/wire.cpp reference/cpp/control.cpp -lcrypto -o /tmp/rr-stress
/tmp/rr-stress 1 100000
/tmp/rr-stress 42 1
```

Arguments are the first unsigned 32-bit seed and session count. A failed check prints its seed, virtual time and reason. Use that seed with count 1 on the same revision. This host test runs independently of the browser and USB consoles.

Each trial starts with a confirmed 30% drive. The test queues signed commands, replies and telemetry on a shared virtual clock with 250 ms steps. About 10% of sends are lost and about a quarter of surviving sends get a second copy. Each copy travels for 1–3 steps or, in one draw out of six, 1–52 steps. Reordering counts arrivals behind a later send in the same direction. These distributions are synthetic.

One random event interrupts each trial — local stop, fault trip, decoder reboot or throttle reboot. Reboots assume a fresh persisted boot ID or throttle epoch. A throttle reboot leaves previously sent commands in flight. The test independently tracks expected forward demand, ticket use, watchdog expiry and the trip latch. After draining traffic and waiting out supervision it checks a fresh claim at zero, replays the original drive and requires a new drive to move.

Setup and final recovery use reliable delivery. These trials do not test clock drift, persistent storage failures, radio hardware, reverse transitions or physical stopping distance.

## Device diagnostics

The panel below the consoles shows the latest counters since each endpoint booted. The JSON trace includes them under `diagnostics.decoder` and `diagnostics.cab`. Offline counters are historical. A dash means the bench has no report. The event log records boots, increases in watchdog stops and command rejections, and startup storage errors.

- **Frames generated** counts outbound messages before transmission. **Frames processed** counts incoming frames passed to the endpoint before authentication. Neither proves successful delivery or acceptance.
- **Simulated drops** counts frames discarded by the selected radio mode at the sender. USB mode cannot measure actual radio loss from these counters.
- **Watchdog stops** counts active decoder sessions that expire on a time check, even at zero demand. Local stops, expired offers and hardware watchdog resets are separate events.
- **Rejected commands** counts negative replies generated by the decoder, even if the reply is subsequently dropped. Invalid frames ignored without a reply do not count.

To see a watchdog stop, claim control, apply demand, select **Drop commands**, press **Emergency stop** and let the window expire. Save a trace before restarting to preserve the counters. **Simulate storage failure** resets both host endpoints and injects the startup error at the console boundary. It does not access flash or serial ports. **Restart simulator** restores normal delivery and starts both endpoints with a new epoch and no control session. Both actions retain the rolling event log.

USB boot causes come from the ESP-IDF reset reason emitted during startup. If you attach after startup, that cause may be unavailable. Use matching wireless builds for both devices. Older builds can show state without diagnostics.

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

## Optional server observation

For a same-host simulated bench, set the same private `RAILRUNTIME_BENCH_KEY` (32 random bytes encoded as 64 lowercase hexadecimal characters) in the launcher and native Go server. See the [server setup guide](https://github.com/railruntime/server/blob/main/docs/bench.md). The endpoint is disabled without the key and in USB mode. The browser and simulator child process do not need this key.

The server sends a fresh 16-byte nonce encoded as lowercase hexadecimal in the `X-Rail-Challenge` header of `GET /observation`. The bench returns a JSON snapshot and `X-Rail-Proof`, the lowercase hexadecimal HMAC-SHA-256 of the ASCII challenge followed by the exact response body, using the decoded key. The response carries a random process instance, console readiness, local trip, radio mode, diagnostics and optional verified sample with age in milliseconds. No command, pairing secret or free-form event text crosses this interface. This authenticates the observation to the polling server. Local processes can still read and operate the bench.

## Browser control and handoff

The optional `--web-control` flag requires a keyed host simulator. It is unavailable in serial mode. Use a matching native server and bind a locomotive in Devices. Start in observation-only mode by omitting the flag.

The simulated handheld (T) and web gateway (W) have separate paired radio records, credentials and request counters for one decoder (D). Each ID ends in the first eleven hex digits of the simulator fingerprint. These are test fixtures. A browser tab is an operator behind the gateway. Both interfaces show the active peer's telemetry.

**Offer to browser** lets an eligible operator claim under **Throttle → Decoder bench**. The standard offer targets the simulated handheld. Only the owner can drive, set functions or renew supervision.

For a targeted transfer, choose **Request control** on the receiving side. One request can wait for ten seconds. The requester can cancel and the owner can decline. Apply zero, wait for acknowledged zero and simulated standstill, then approve. The owner sends Stop. Only confirmed inhibition opens a new ten-second offer reserved for the requester. Claim it explicitly at zero. A request never renews supervision. With no pending request, **Pass to browser** and **Pass to handheld** still allow an open transfer to the opposite interface.

Both interfaces can request a wireless emergency stop. An unconfirmed request can leave the previous demand active. Use **Local stop** and verify inhibition when in doubt. The decoder watchdog remains independent of the server. Loss of a browser or server does not itself send a stop. There is no board support or physical feedback.

### Host command contract

With opt-in enabled, signed observations include the control revision, owner type, opaque actor, offer target, requester, reservation, peerControl flag, decoderId, handheldId, gatewayId, cab display state and acknowledged demand. The server sends a bounded JSON body to loopback `POST /control` with `instance`, `revision`, `actor`, `command` and `expires` (Unix milliseconds). The actor is a 64-character lowercase hex identifier. Commands are `claim`, `keep`, `drive N` in signed thousandths, `request`, `cancel`, `approve`, `decline`, `handoff`, `fn S V` with slot 0–7 and value 0 or 1, and `stop`. The proof header uses HMAC-SHA-256 over the ASCII prefix `control-v1:` followed by the exact body, encoded as lowercase hex with the same private bench key. The receiver rejects expired or repeated proofs, deadlines over 1500 ms ahead and mismatched instances. The local simulator enforces a matching control revision except for Stop. HTTP success confirms forwarding only. Actual command outcomes arrive through the signed observation channel.

### Host profile synchronization

The server sends a signed `profile` command to the existing host control endpoint. The payload includes the instance, control revision, expiry, profile fingerprint in both `actor` and `profileId`, and a `settings` object with an ordered eight-element `profile` array, `performance` and optional `calibration` in the handheld snapshot format. Each slot contains `label`, `enabled`, `pulse` and optional `pulseMs` (100–5000, default 1000). The launcher keeps labels outside the C++ console. The optional integer `output` selects channel 1–8 and defaults to slot index plus one when omitted. The signed observation advertises `control.outputMapping`. The launcher sends `effect-profile` with the revision, fingerprint, eight numeric settings (−1 disabled, 0 toggle, positive milliseconds for a pulse) and eight channel numbers. Eight groups of four integers follow in slot order. Each group encodes behavior (0 steady, 1 forward, 2 reverse, 3 flash, 4 alternate), brightness, phase duration and partner channel (zero for single outputs). The launcher and decoder reject out-of-range channels and conflicts between enabled slots. A disabled slot can retain its assignment without driving a channel. These simulated channels have no board pin assignments.

The launcher appends the same numeric motion settings used by the roster simulator, with group mode, orientation and trim disabled. Signed observations advertise `control.motionProfile` and include signed simulated speed in tenths of a percent as `control.speed` after installation. This is local model output. No speed measurement is added to radio telemetry.

Motion changes require an inhibited decoder. Use **Local stop** if settings are waiting. Function-only changes with identical motion settings can apply at standstill with zero demand. The applied profile ID covers equipment identity, functions, performance and calibration. Older servers sending a top-level function array retain direct response. Update both repositories together to use the combined configuration.

Launchers advertise `control.outputEffects`. The optional JSON properties are `behavior` (steady, forward, reverse, flash, alternate), `brightness` (1–100, default 100), `intervalMs` (100–5000, default 500) and `partner` (1–8, required only for alternate). A new on command starts the primary phase. Phase timing uses elapsed decoder milliseconds. Zero demand retains direction until inhibition resets it to forward. Pulses cut off the whole effect. Disabled slots reserve neither channel.

For each new telemetry sample received by the simulated cab, the host reporter appends eight three-digit channel levels. The signed bridge exposes these as `sample.levels` in OUT 1–8 order. A dark phase can have an active logical bit. Levels may miss short phases or appear constant when sampling repeats at the same phase. These diagnostics are local to the simulator and are absent from radio and USB telemetry.

The simulator rejects changes during motion, a trip, uncertain communication or a revision mismatch. Accepted changes clear all outputs without renewing the watchdog. The handheld switches labels only after decoder confirmation. The signed observation echoes the applied fingerprint as `control.profileId`. Configuration survives simulated reboots in the running process. Restarting the launcher needs a new server sync. The radio command and function mask formats are unchanged. Persistent device provisioning is outside this host simulation.

## Offline journal

For a keyed local simulator add `--web-control --journal /private/path/yard.sqlite`. Use a private directory and a separate file per bench. Reuse the file and key after restarting. A different key needs a fresh file. The journal is optional and unavailable in wired diagnostic mode.

A background writer retains the last 4096 events in SQLite. A bounded queue keeps storage delays off the control path. Abrupt power loss can lose pending writes. Overflow is reported on the next successful enqueue. Motion duration measures completed simulated motion intervals using the monotonic clock. An interrupted run has no inferred end. The controller type identifies an interface, not a person.

Signed observations advertise a random 32-hex stream ID. The local server reads up to 32 rows after its committed sequence with GET /journal/{stream}/{after}. X-Rail-Challenge is a fresh 32-hex nonce. X-Rail-Read authenticates the bytes of `read:` followed by nonce and path. X-Rail-Proof authenticates `page:` followed by nonce, path and raw response bytes. Both use hex HMAC-SHA256 with the monitor key. Each event carries seq, at (Unix milliseconds), profile (confirmed configuration digest) and message. Reading never deletes data or renews control.

### Simulated handheld revocation

Stop the host and restart it with its usual key, `--web-control --journal /private/path/yard.sqlite` and `--handheld-access revoke`. Omit the access option on subsequent starts. Use `--handheld-access restore` once to re-enable the peer. New processes start without a control grant. The desktop bridge refuses handheld offers, requests, claims, functions, dial commands and transfers while revoked. Stop requests remain available. An offered browser may still claim the simulator.

This rehearses a local operator policy. It depends on launching with the same journal and protects only the desktop bridge. Someone controlling the workstation can replace the file or run the simulator directly. No physical radio credentials are revoked.

## Linked virtual handheld

A local virtual panel can use a running `--web-control` simulator once paired and bound in Devices. Use one keyed host process per locomotive. The virtual handheld and original desktop console share the same handheld peer. Use one input surface at a time. This does not enable remote control of serial hardware.

The server exports `railruntime.linked-handheld.v1` with one to four entries in `locomotives`. Each contains the display name (`name`), loopback port (`port`), decoder ID (`decoderId`), simulator process identifier (`instance`) and confirmed equipment settings digest (`profileId`). These identify the expected local simulation. They carry no credentials. The file is a snapshot and cannot track roster edits or service status offline.

* GET /state exposes the local process identifier as `panelInstance` on web-controlled benches. Match it, the decoder and profile before enabling input.
* POST /command accepts JSON with target `virtual`, instance, profileId, revision and command on the trusted loopback interface. Only the current instance may accept Stop. Other commands also require current ownership revision, matching profile and enabled handheld access. Commands include offer, claim, keep, request, approve, decline, cancel, handoff, stop, `fn SLOT ON` and `dial DELTA REVERSE LIMIT`. Delta is a signed change in magnitude in thousandths, reverse is 0 or 1 and the local limit is 1–1000. The stricter of decoder and handheld limits applies.
* The host rechecks the revision after advancing timers. Dial events use the existing cab and radio path. Request acceptance at HTTP level only indicates dispatch. Inspect subsequent feedback for ownership and actual decoder state. Closing a page does not stop a locomotive. Use Stop, verify inhibition and use the decoder's local stop if uncertain.

This is a local bench interface. Only use trusted hosts and files. Browser commands from the Go server continue through the signed control interface.

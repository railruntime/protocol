# Turnout feedback rehearsal

Proposed host examples for a single simulated hub. [Replay trace](turnout.jsonl) records one JSON object per action with an optional event or rejection and the resulting status. No wire encoding or control authority is assigned. See the [server device proposal](https://github.com/railruntime/server/blob/main/docs/device-boundary.md).

## Reading the trace

The fixture has three fixed channel IDs on one implicit device. The turnout command targets normal for main and reverse for siding. The points sensor reports normal, reverse or unknown. An independent block detector reports clear, occupied or unknown. RFID is outside this model.

- Bind starts a new session within the running harness. This models operator reconciliation after a peer reboot. A disconnect cancels pending commands and invalidates both sensors. An interrupted reservation still excludes the competing route until explicit release.
- A request reserves a route and identifies a session, request number, channel, target and lifetime. The acknowledgement echoes the session and request. Acceptance alone leaves both readings unknown. A late acknowledgement cannot restore an expired request.
- Request, acceptance and simulated start each advance the snapshot number. Each requires new samples for subsequent decisions. For each session, snapshot and channel, only increasing positive sequence numbers count. A sample from a prior snapshot cannot satisfy a new one.
- Only matching points and a clear block after acceptance allow an explicit simulated start. The fixture assumes other route checks pass. Real Dispatcher checks must still apply. Start records a single decision and sends no motion. A fresh clear block and known points are required for manual release. After start the points must still match. After timeout both readings must postdate expiry.
- The harness uses ten seconds of monotonic elapsed time from receipt for readings and from issuance for commands. This short interval is for manual tests only. No economic clock is involved.

## Scope

The sample assumes immediate local delivery. A real link still needs bounded sample age for delayed, previously unseen reports, stable device and boot identities, authenticated binding and recovery across full process restarts. Session counters here last only for one process. Occupancy after start, train passage, local stopping and automatic release need separate models.

To compare sibling checkouts, run `python3 -B ../hub/bench.py --demo | diff -u turnout.jsonl -` from this repository.

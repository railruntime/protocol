# Local hub process trial

This desktop experiment exercises the separation between a throw request, acceptance and feedback described in [TURNOUT.md](TURNOUT.md). The Python peer polls a native server on the same trusted computer. This is a simulator contract only. It does not select a board transport or provide train protection.

## Session

An administrator disconnects a wired hub and requests `pair` via `PUT /api/layout/hub`. The response alone includes a private `pairingCode` valid for two minutes. Keep it out of logs, command lines and saved configuration. Wiring stays fixed through pairing and operation.

Send JSON to `POST http://127.0.0.1:8080/api/hub-peer` with `Authorization: Bearer <code>`. Use a direct connection. Do not expose this endpoint through a proxy. Browser cookies confer no access.

```json
{"sequence":0,"samples":[]}
```

A successful join consumes the code and returns a distinct, memory-only bearer in `secret`. Use it for this hub's remaining requests. The example uses placeholders.

```json
{"secret":"SESSION","sequence":1,"channels":[{"number":1,"target":{"turnout":"Summit"}},{"number":2,"target":{"block":"North","section":"Curve"}}]}
```

## Reports and requests

Send exactly one sample per assigned channel using the sequence from the last response. The Python process waits 400 ms between exchanges. Points can read normal, reverse or unknown. A detector can read occupied, clear or unknown.

```json
{"sequence":1,"samples":[{"number":1,"value":"normal"},{"number":2,"value":"clear"}]}
```

If Dispatcher has requested a throw, the reply includes a request number and position on that channel.

```json
{"sequence":2,"channels":[{"number":1,"target":{"turnout":"Summit"},"request":1,"position":"reverse"},{"number":2,"target":{"block":"North","section":"Curve"}}]}
```

Echo the request number in each following sample until the reply drops the request. Repeated requests with the same number must never restart motion. The server ignores the point value on first acknowledgement. Only a subsequent known reading settles the throw, including a position that disagrees with the command.

```json
{"sequence":2,"samples":[{"number":1,"ack":1,"value":"unknown"},{"number":2,"value":"clear"}]}
```

After the next reply repeats request 1 with sequence 3, report the actual simulated position.

```json
{"sequence":3,"samples":[{"number":1,"ack":1,"value":"reverse"},{"number":2,"value":"clear"}]}
```

Invalid samples reject the complete snapshot (400). Unexpected sequence or acknowledgement yields 409. Missing or expired credentials yield 401 and nonlocal or browser-origin requests yield 403. Detector changes within a snapshot have no relative order. Multiple changes on one locked route prevent automatic release.

## Recovery and limits

Five seconds without an accepted exchange or ten seconds without a known point result after a throw ends the session. Withdraw indications, cancel pending work and hold interrupted routes for manual review. A lost reply leaves the sequence uncertain. Stop the peer, disconnect or wait for timeout, then pair again. Never resume from cached readings. Plan replacement and server restart also discard sessions.

The trial trusts the process to supply fresh values. Arrival time cannot prove physical sample age. Persistent identity, secure remote transport, independent position sensing and local emergency behavior remain open.

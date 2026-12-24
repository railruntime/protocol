# Handheld input settings over USB

Experimental v1 for the idle throttle simulation. Use only a trusted local console and an isolated bench. The primary console defaults to UART0 at 115200 baud via a USB serial bridge. Opening the port may reset the board. This channel has physical access trust only. Neither the token nor the board identifier authenticates a writer. No driving, pairing or wireless commands are defined here.

## Exchange

Use one ASCII request at a time, fewer than 128 bytes before LF. Accept CRLF replies. Use a fresh eight-digit lowercase hexadecimal token per request. Ignore logs and unrelated tokens. The 12-digit lowercase hexadecimal board ID is the eFuse base MAC without separators. It distinguishes boards locally and is independent of the railroad device identity.

```text
RR INPUT 00000001 GET
RR HANDHELD 00000001 001122334455 1 0 0 0 25 1000 1 0 0 1 2
RR INPUT 00000002 SET 001122334455 1 0 0 1 25 600 1 1 1 0 2
RR HANDHELD 00000002 001122334455 1 1 0 1 25 600 1 1 1 0 2
```

After the board ID, SET carries the expected revision in the same record format that a successful GET or SET returns. Use canonical decimal integers separated by single spaces.

| Field in order | Values |
| --- | --- |
| Version | 1 |
| Revision | 0 for absent record (compiled defaults), then 1–2147483647 |
| Direction switch | 0 signed dial, 1 separate switch |
| Invert dial | 0 or 1 |
| Step | 1–1000 thousandths per detent |
| Demand limit | 1–1000 thousandths in either direction |
| Fast turn multiplier | 1–4 |
| Extra reversal confirmation | 0 or 1 |
| Left key, right key, lever | Three integers. Each accepts −1 for unused or 0–7 for function slots. Keys also accept 8 for explicit renewal. Lever requires a pulsed slot at runtime. |

The idle writer checks board ID, revision and profile validity. An identical record returns unchanged. A change requires a passing simulation, one revision increment, commit and successful readback. No revision wrap. Clients compare a fresh GET to the editing baseline before writing and verify both the SET result and another GET. After interruption read again before attempting changes. A missing acknowledgement does not establish whether storage changed.

Errors replace the entire record with `ERROR` and one word. DEVICE and STALE require re-reading the target. FORMAT and PROFILE mean invalid requests. TEST means the simulation failed. STORAGE and FULL require inspection. Malformed framing may be ignored. Corrupt storage or startup test failure blocks console setup and prints `RR STORAGE_ERROR` or `RR INPUT_TEST_FAILED`. Never erase shared pairing storage to recover automatically.

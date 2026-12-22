<!-- SPDX-License-Identifier: Apache-2.0 -->

# Standalone control review

See the [draft control contract](CONTROL.md) for the proposed behavior and [host tests](reference/README.md) for simulation coverage. No encoding, timing value or radio transport is fixed. Run each future scenario with the server and hub absent.

## Proposed exchange

1. The decoder starts inhibited. Discovery identifies a peer but conveys no movement authority.
2. Establish an authorized control session for one logical locomotive. Show the throttle which device acknowledged the session.
3. Accept a fresh target speed and direction only within that session. Report acceptance separately from actual motor state.
4. An emergency stop or loss of authorized supervision invalidates pending motion. The decoder enforces its local response even if acknowledgments cannot be delivered.
5. Require explicit reauthorization and a fresh motion request after recovery. Clearing a fault alone cannot start motion.

## Acceptance cases

| ID | Stimulus | Expected observation |
|---|---|---|
| S1 | Reboot decoder with an old speed request queued | Output remains inhibited. Old session traffic cannot restore motion. |
| S2 | Drop an acknowledgment and repeat the request | No duplicate effect. Throttle indicates uncertainty until reconciled. |
| S3 | Deliver older speed after newer zero target | Older request cannot override zero. |
| S4 | Send competing throttle commands | Unauthorized sender cannot take control or extend the active session. |
| S5 | Deliver stop while a speed update is pending | Stop takes precedence. Delayed speed cannot restart motion. |
| S6 | Lose the link during motion, then reconnect | Decoder enters its defined safe state locally. Reconnection leaves motion inhibited. |
| S7 | Repeat expired heartbeats or send incompatible versions | Invalid traffic cannot sustain motion authority. |
| S8 | Reset the throttle with a nonzero stored target | No automatic replay or movement on pairing. |
| S9 | Drop Stop and delay a previously issued Heartbeat | Supervision expires no later than the original ticket deadline. |

For each case record both endpoint revisions, initial state, ordered messages, injected faults, decoder output trace, elapsed time, throttle display and result. Distinguish command receipt from a verified physical stop.

## Decisions required before firmware implementation

Define speed units, direction-change interlock, session ownership, authentication, stop scope and reset authority. Specify freshness across sequence rollover and reboot. Select watchdog timing and stopping profiles from reviewed measurements. Decide how to handle a lost stop packet while other traffic continues. A radio stop cannot substitute for independent power cutoff.

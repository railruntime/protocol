<!-- SPDX-License-Identifier: Apache-2.0 -->

# Direct locomotive control · draft 1

**Proposal for simulation and review.** One throttle addresses one decoder. There is no server, hub, simulation clock or network time dependency. This draft defines logical messages. See the [experimental datagram layout](WIRE.md) for one possible encoding. No ESP-NOW frame format, pairing method, physical watchdog duration or motor behavior is approved.

## Why use a decoder-issued challenge?

A sequence number detects reordering but cannot date a never-delivered packet. A receiver-issued, single-use challenge puts an upper bound on a message's age using only the decoder's monotonic clock. The tradeoff is one round trip per accepted update. Measure latency and packet loss before choosing this over a window of outstanding requests.

## Message fields

| Field | Meaning |
|---|---|
| version | Exact draft version 1. No negotiation or fallback. |
| sender, target | Stable logical identifiers for the throttle and decoder, independent of transport addresses. |
| boot | Fresh decoder incarnation. Never reuse after reboot. |
| request_id | Unique request correlation ID per throttle and decoder boot, preserved on retransmission. |
| kind | Claim, Drive, Set function, Heartbeat or Stop. |
| session | Decoder-issued exclusive grant ID within this boot. Zero for Claim and Stop. |
| ticket | Single-use challenge within this boot. Zero for Stop. |
| demand | For Set function this field holds the [absolute output code](WIRE.md#set-function). For Drive it holds a signed integer from −1000 to +1000 in thousandths of full requested output. Positive means locomotive forward, negative reverse, zero requests no drive. |

The reference represents absent demand by zero. Identifiers and counters are abstract. A real binding must prevent reuse, including at counter exhaustion, by inhibiting and changing incarnation before wrap. Authenticate the whole message and bind the sender to a provisioned identity before processing. The model injects that identity out of band. Message fields alone never prove identity.

## Exchange

1. **Discover.** Observe the logical ID, boot and inhibited state. Discovery cannot grant control. A trusted local authorization action opens a short claim window for one provisioned throttle. Its offer names the peer, boot and initial ticket. This abstracts the operator action without selecting pairing hardware.
2. **Claim.** The selected throttle explicitly accepts that ticket. The decoder consumes it and issues a session with demand zero. The response includes the next ticket. No stored target transfers to this session.
3. **Drive.** Send an absolute demand using the current ticket. Reversal requires a zero request followed by independent local confirmation of standstill. An unsafe direction request from the owner on a valid ticket cancels the grant. Later feedback cannot make a replay valid. Unknown motion blocks direction changes. The model accepts a first direction only with confirmed standstill.
4. **Heartbeat.** Renew supervision without changing demand. Only the owner may send Drive, Set function or Heartbeat. Set function renews supervision without changing motor demand. Inhibit clears all outputs, including timed pulses. Allow one pending request. Loss of an acknowledgement means uncertainty. Stop sending ordinary updates until reconciled. This prototype uses stop and reacquisition for recovery.
5. **Stop.** Any provisioned stop-authorized peer may inhibit this decoder in its current boot, regardless of ownership, ticket or session. Cancel outstanding offers and grants. Repeated stops remain effective, including a delayed stop after a new grant in that boot. A stop never enables motion. A local fault or stop bypasses the network entirely.
6. **Recover.** Clearing a local trip, receiving traffic or restoring power cannot restore a grant. Require fresh local authorization, explicit Claim and a new Drive. Throttle restart discards the target and all pending requests.

## Freshness and reporting

The decoder checks expiry before processing each input and independently during silence. Each new ticket expires at issue time plus a bounded window. A valid ordinary request consumes its ticket and grants supervision only until **that ticket's original expiry**. Issue the next ticket at acceptance. The current supervision deadline still applies if it comes first. Equality counts as expired. A repeated or rejected message cannot extend either deadline.

If Stop is lost, the throttle abandons ordinary transmission immediately. One already issued command may still arrive. Its original ticket deadline bounds residual authority. No claim of immediate remote stopping is possible. Keep independent local protection and power cutoff available.

A reply echoes the request identity and reports accepted or rejected, reason, boot, active session, next ticket for the owner and current requested demand. Reject wrong version, target, identity, boot, kind, session, ticket, demand or unsafe direction. Ignore replies unrelated to the current request. An acknowledgement confirms a logical decision only. Actual speed, motor output and verified stop remain unknown without independent feedback.

## Worked trace

Illustrative window of ten abstract ticks, with no conversion to physical time.

| Tick | Event | Decoder result |
|---|---|---|
| 0 | Offer ticket 1 to A | Inhibited |
| 1 | A claims ticket 1 | Session 1, zero demand, ticket 2, deadline 10 |
| 3 | A requests +250 on ticket 2 | Demand +250, ticket 3, deadline 11 |
| 4 | A sends Heartbeat on ticket 3 | Delayed in transit |
| 5 | A sends Stop and abandons updates | Stop lost |
| 10 | Delayed Heartbeat arrives | Deadline 13, from ticket 3 issued at tick 3 |
| 13 | No more packets | Session invalid, inhibited, demand zero |

See [acceptance cases](STANDALONE.md). Before firmware work, review stop scope, reset authority, authenticated pairing, boot uniqueness, measured timing margins, direction feedback and independent protection. None of these simulations validates physical stopping.

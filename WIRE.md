<!-- SPDX-License-Identifier: Apache-2.0 -->

# Direct control datagrams · draft 1

Experimental representation of [direct locomotive control](CONTROL.md). One datagram contains exactly one message. All offsets are decimal bytes, starting at zero. Integers are big-endian and unsigned except signed two's-complement demand. There is no implicit padding, length prefix or trailing data. Read fields explicitly, without casting a buffer to a native struct.

## Common header

| Offset | Width | Field |
|---|---|---|
| 0 | 2 | ASCII RR (hex 52 52) |
| 2 | 1 | Version 1 |
| 3 | 1 | Kind from the table below |
| 4 | 12 | Sender logical ID |
| 16 | 12 | Recipient logical ID |
| 28 | 8 | Nonzero decoder boot ID, including in throttle requests |

IDs are distinct, case-sensitive, 1–12 ASCII letters, digits, underscores or hyphens, padded on the right with zero bytes. They are provisioned device identifiers, independent of road numbers and radio addresses. No broadcast address is defined.

| Kind | Direction | Total bytes |
|---|---|---|
| 1 Claim, 2 Drive, 3 Heartbeat, 4 Stop | Throttle to decoder | 62 |
| 5 Offer | Decoder to throttle | 44 |
| 6 Reply | Decoder to throttle | 90 |
| 7 Telemetry | Decoder to throttle | 56 |
| 8 Set function | Throttle to decoder | 62 |
| 9 Telemetry with functions | Decoder to throttle | 57 |

## Requests and offers

An Offer carries one nonzero eight-byte ticket at offset 36. The decoder issues it following local authorization. Receiving it alone cannot grant authority.

| Request offset | Width | Meaning |
|---|---|---|
| 36 | 8 | Nonzero throttle request ID |
| 44 | 8 | Session, nonzero for Drive, Heartbeat and Set function only |
| 52 | 8 | Ticket, nonzero except for Stop |
| 60 | 2 | Drive demand from −1000 through +1000, Set function code 0–15, otherwise zero |

Use a new request ID for each new operation, including repeated Stop actions. Retransmissions preserve the entire request. Never reuse IDs for the same throttle and decoder boot, including after throttle reset. This ID correlates responses. Only the decoder's tickets bound command freshness. In this draft, the session ID equals the successful Claim ticket. Each issued ticket increases within the decoder boot. Inhibit before exhaustion, never wrap.

### Set function

Kind 8 uses the request value at offset 60 as an absolute output command. Bits 0–2 select slot 0 through 7. Bit 3 is the requested state (1 on, 0 off). All other bits must be zero. For example, code 8 turns the headlight on and code 0 turns it off. The command consumes a session ticket just like a heartbeat. The reply echoes the function code in its request body and reports unchanged motor demand at offset 88.

The default standalone mapping in slot order is headlight, bell, whistle, cab light, smoke, engine sound, accessory 1 and accessory 2. Setting the whistle on starts a one-second pulse using the decoder's millisecond clock. A new authorized on command starts a new pulse. Replaying a consumed ticket cannot extend it. Other outputs latch until cleared. On a configured host bench the local profile overrides these defaults per slot. Disabled slots reject requests without renewing supervision. Pulse timers are independent. Labels, timings and output routes are outside this datagram. Commands and telemetry always use logical slots. A host decoder can map each enabled slot to one simulated channel or an exclusive alternating pair from 1 through 8. An active bit remains set through dark phases and direction gating. Brightness snapshots are host diagnostics outside the radio packet. Disabled slots always report off, even when another function uses their former channel. Inhibition clears all eight outputs.

## Reply

Reverse the sender and recipient of a correctly addressed request. Use the decoder's current boot in the header. Match the authenticated decoder, boot and complete echoed request to the pending operation. An older or unmatched reply cannot change authority. If the boot changes, inhibit and reconcile through fresh authorization.

| Offset | Width | Field |
|---|---|---|
| 36 | 1 | Request kind 1–4 or 8 |
| 37 | 1 | Result code |
| 38 | 8 | Original requested boot |
| 46 | 26 | Exact request bytes 36–61 |
| 72 | 8 | Current session, or zero when inhibited |
| 80 | 8 | Next owner ticket, zero on rejection or Stop |
| 88 | 2 | Current logical demand, zero when inhibited |

Result codes are 0 accepted, 1 identity, 2 target, 3 format, 4 version, 5 boot, 6 kind, 7 demand, 8 ticket, 9 offer, 10 session and 11 direction. Some logical errors never produce a wire reply. Silently discard malformed, unsupported, unauthenticated and misaddressed packets before dispatch. Do not refresh supervision on rejection. Accepted Stop reports all three state fields zero. Acknowledgement of Stop does not establish physical standstill.

## Telemetry

| Offset | Width | Field |
|---|---|---|
| 36 | 8 | Nonzero increasing sample sequence per decoder boot |
| 44 | 8 | Session, zero when inhibited |
| 52 | 2 | Logical demand in the same units as Drive |
| 54 | 1 | Observed motion, 0 unknown, 1 stationary, 2 moving |
| 55 | 1 | Local trip, 0 absent, 1 active |
| 56 | 1 | Kind 9 only. Active function mask, bit N for slot N. Must be zero without a session. |

Kind 7 omits the mask and leaves functions unknown. Both sample kinds share one sequence space. Peers without support for kind 9 cannot observe these new samples. Use matching builds.

A trip requires session and demand zero. A locomotive may still be moving with zero demand. Report unknown without independent feedback. Bind observations to the authenticated source, intended recipient and confirmed boot. Discard duplicate or older sequences even after display expiry. Clear the view on boot change and explicitly rebind. On a local receipt timeout show unknown. A delayed new sample may itself be old. Never use display freshness for movement permission or to renew a control session.

## Interoperability fixtures

[Apache-2.0 test vectors](vectors.json) contain hex strings without delimiters. Device A addresses decoder 77 in boot 1. The examples assume independent confirmation of standstill before the reverse request.

| Key | Expected meaning |
|---|---|
| offer, claim, granted | Ticket 1, request 1, session 1 and next ticket 2 |
| reverse, drive_ack | Request 2, session 1, ticket 2, demand −250 (FF 06), next ticket 3 |
| duplicate | Repeated reverse rejected with result 8 and no new ticket |
| heartbeat, stop | Request 3 with ticket 3, then request 4 with no session or ticket |
| telemetry | Sample 1, session 1, demand −250, unknown motion, no trip |
| trip | Sample 2, no session or demand, still moving, local trip active |
| lamp, lamp_ack | Alternate continuation after heartbeat, request 5 on ticket 4 turns on slot 0. Demand stays −250. |
| functions | Sample 3 with headlight on and all other slots off |

## Boundary and open decisions

The codec checks shape and field consistency only. It supplies no integrity, authentication, confidentiality or transport. A well-formed altered packet can pass. Peer identity must come from outside the datagram. The host exercises a single simulated lifetime. Durable counters across power loss, provisioning, radio protection, delivery deadlines, maximum frame size including transport overhead and feedback capabilities need review before linking devices. Discovery is out of scope.

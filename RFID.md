<!-- SPDX-License-Identifier: Apache-2.0 -->
# Simulated RFID passage v1

**Draft file interchange for local rehearsals.** One UTF-8 JSON object represents one explicitly grouped observation window at one checkpoint. It carries no command authority. Physical transport, device authentication, radio technology and automatic window detection remain open.

```json
{
  "format": "railruntime.rfid.sim.v1",
  "passageId": "3f8d9e55-100a-489c-88da-35b22a9f8701",
  "observedAt": "2026-01-02T03:04:05.123Z",
  "reader": "reader-1",
  "checkpoint": "west-yard",
  "reads": ["A101", "A101", "B202", "FFFF"]
}
```

- All six fields are required. Reject unknown fields and unsupported formats. Maximum file size is 16 KiB.
- passageId is a lowercase UUIDv4 generated once per window. Resend the same file on retry. An identical replay returns the original result without another insert. Reject reuse with different content. A new window has a new ID even if its tags match.
- observedAt is the window timestamp in UTC with exactly three fractional digits and a final Z. Record receipt time separately. Reject future times. Rehearsal clocks must agree.
- reader and checkpoint are separate local IDs, each 1–48 lowercase ASCII letters, digits or hyphens starting with a letter or digit. A checkpoint identifies a place and a reader identifies a source. The receiver checks the pair against its registry.
- reads contains 0–128 tag strings in reader order. Each string encodes 1–32 bytes as uppercase hexadecimal, two characters per byte, retaining leading zeros. Use synthetic IDs only. These bounds are interchange limits, not a tag technology choice.
- Keep raw order. Summarize matching tags once per window with counts in first-read order. An empty window reports no reads. A missing read cannot prove absence. Reader order does not establish direction, coupling, position between readers or complete passage.

Match against eligible assignments at observation time. Preserve unknown tags. Never retroactively reinterpret stored sightings when a tag changes. The example has four reads and three distinct tags. Its fixed time is for parser checks. Generate a fresh passage after registering the checkpoint and tags for a live rehearsal.

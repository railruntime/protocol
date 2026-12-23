<!-- SPDX-License-Identifier: Apache-2.0 -->

# Diagnostic firmware identification

The pairing and wireless ESP-IDF images print a version line at startup and in response to a local `RR VERSION` line at 115200 baud. The command is handled outside the control and provisioning parsers. It sends no radio packet, changes no stored record and does not renew control. Use a stopped, isolated bench. Opening a port can reset a board. A failed startup may print the version and then stop accepting queries.

```text
RR VERSION 1 <role> <target> <profile> <application> <protocol>
```

Fields are space separated. Format 1 uses role 1 for the decoder and 2 for the handheld. Targets are esp32s3 and esp32c3. Profiles are pairing and wireless. Both revisions are full lowercase Git commit IDs. A modified checkout adds `-dirty`. Missing Git metadata yields `unknown`. The build reads the actual source directories on every build, including incremental builds.

For a conservative match require one of each role, the same image profile, known clean application builds and identical clean protocol revisions. The two application repositories have independent revisions. Targets may differ. A mismatch calls for review. A match cannot prove authenticity, compatible board wiring, persistence or working radio communication. This report is diagnostic metadata, not a signed release manifest.

## Update checks

Record both running versions and save the [pairing identities](PAIRING.md#operator-workflow) before updates. Review [storage compatibility](PAIRING.md#power-loss-and-recovery) first. Earlier images without this query are unidentified. Never infer their storage format from a missing response. Use matching diagnostic images on both ends and compare reported revisions to the intended checkouts after restarting. The default simulation and discovery images do not implement this query.

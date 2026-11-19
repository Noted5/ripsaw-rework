# 005: Transcript logging for high-rate stream data

Date: 2026-11-19

## Context
CLAUDE.md requires logging every USB control transfer while the device is open. This device has no vendor control transfers. Its commands are bulk packets on EP 0x01 and replies on EP 0x81, and all of those are logged in full. The video stream on EP 0x83 runs at up to ~249 MB/s in 64 KiB transfers. Logging each transfer's bytes as hex would add hundreds of MB per second of text.

## Choice
- Every command (EP 0x01) and reply (EP 0x81) stays logged in full, with its allowlist ID.
- EP 0x83 stream transfers: one line at stream start (endpoint, count, size, transfers in flight), one line per transfer whose status is not OK, and one summary line at the end (completed, ok, timeouts, errors, bytes). The stream bytes themselves go to the raw capture file (`captures/raw/`, git-ignored, hash noted in the batch document).
- The one-at-a-time fallback used by the replay transport logs as before.

## Reason
Keeps the safety value of the transcript (every host-to-device byte, every reply, every stream error) without making it unusable.

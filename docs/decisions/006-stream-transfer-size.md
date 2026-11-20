# 006: Stream reads are 64 KiB transfers, 32 in flight

Date: 2026-11-20

## Context
EP 0x83 carries 1080p60 UYVY at ≈ 249 MB/s. With 16 × 64 KiB transfers in flight (1 MiB, ≈ 4 ms of data) a 10-minute run lost 8 frames, although USB reported no errors. Larger buffering seemed the obvious fix.

## Evidence (60 s runs each, same card and set-up)
| In flight | Frames | Lost | USB timeouts |
|---|---|---|---|
| 16 × 64 KiB | 3,599 | 0 | 0 |
| 32 × 64 KiB | 3,599 | 0 | 0 |
| 64 × 64 KiB | 3,599 | 0 | 0 |
| 16 × 128 KiB | 2,375 | 10 | 16 (stalled) |
A 10-minute run with 32 × 256 KiB stalled after 3 s. 10 minutes with 32 × 64 KiB: 0 lost (`docs/test-report.md`).

## Choice
64 KiB transfers, 32 in flight (2 MiB, ≈ 8 ms). The Windows driver also reads 64 KiB transfers. Transfer size and depth are environment knobs (`RS_XFER_KB`, `RS_INFLIGHT`) for future experiments only.

## Reason
Transfers larger than 64 KiB make the card lose data and eventually stop the stream (cause unknown; `INFERRED`: the FX3's DMA buffering assumes ≤ 64 KiB host requests). Depth is the safe way to add headroom.

# Batch F: FPGA input format, stream start, first stream bytes (review)

Status: **approved by the user and sent, 2026-11-19. Stream format confirmed; content is colour bars, not the Mac's picture (open question).** Produced by `ripsawctl stream --dry-run` (transcript `captures/transcripts/2026-11-19-230449-stream.txt`: guard reads only, no writes).

## Goal
Make the FPGA accept the receiver's 1920 × 1080 60p video, start the stream, and read a bounded amount from EP 0x83. Then check the bytes offline for the framing recovered from the driver (spec §7): markers `00 FF FF C0` (unit start plus 4-byte checksummed header), `00 FF FF C1` (end plus 5-byte trailer) and `00 FF FF 58` (length-prefixed side block, probably audio). This is the first test of the stream format on hardware.

## Steps (FPGA = I²C 0x20, wire 0x10, bus 0)
| # | Packet / action | Meaning | Evidence |
|---|---|---|---|
| 0 | `01 10 01 06 00` | reg 0x06 `VI_CLR_FMT` := 0 (UYVY 4:2:2; bit 2 flag clear) | `CLFE3::SetVideoInputFormat` (`0x3c9dc`): UYVY → code 0; the format chosen from the application's FourCC in `0x14608` (spec §7.6, §9) |
| 1 | `01 10 01 01 0C` | reg 0x01 `LFE_VI_RES` := 12 (1920 × 1080) | same function; code table in spec §9 |
| 2 | `01 10 01 02 00` | reg 0x02 `LFE_VI_FR` := 0 (60p) | same |
| 3 | `01 10 01 05 02` | reg 0x05 `SYS_CTL` := read value (0x00) \| 0x02, "work mode" | `CLFE3::SetWorkMode` (`0x3cf04`), called after the format and again at stream start |
| 4 | `01 10 01 08 03` | reg 0x08 := 3, stream start | stream start `0x23838` → `0x3d404(fpga, 1)` |
| 5 | wait 100 ms | as the driver | `0x23a70` waits 100 ms before queueing reads |
| 6 | 128 bulk IN reads of 64 KiB on EP 0x83, 1 s timeout each (≤ 8 MiB) | stream data, saved to `captures/raw/` (git-ignored) | driver reads 64 KiB transfers on the stream pipe (spec §4.5, §7.1); EP 0x83 from pipe selection (§4.2) |
| 7 | `01 10 01 08 01` | reg 0x08 := 1, stream stop | stream stop path: `0x3d404(fpga, 0)` |

The second `SetWorkMode` at stream start would write the same value again (0x02). It is omitted as a no-op.

## Guard (checked before step 0; on failure nothing is sent)
FPGA reg 0x00 = 0x64, reg 0x05 = 0x00, reg 0x06 = 0x00; receiver TMDS-locked (IO 0x6A & 0xE0 = 0xE0) at 1920 × 1080, powered (IO 0x0C = 0x42).

Guard amendment (2026-11-19, after the first run): SYS_CTL may also read 0x02, the value batch F itself leaves behind (the driver's stop only resets reg 0x08). The planned packet is then byte-identical to the approved F-WORK (`01 10 01 05 02`). No new packet. Repeat runs may use more stream reads (up to 1024 × 64 KiB). Reads only; the writes are unchanged.

## Deliberately not in this batch
- The FPGA's PWM/LED writes from `HardwareInit` (0x87, 0x89, 0x80–0x86): they look like LED control, not the video path. Added later if the stream does not start.
- The VX8897 (I²C 0x30): only created when the unread DevConfig bit 1 is set (decision 003). Its register tables are frame-rate conversions; probably the pass-through output or a low-bandwidth mode (`INFERRED`). First suspect if no data arrives.
- Asynchronous, overlapping reads: this probe reads one transfer at a time, so data will be lost between transfers and frames will be incomplete. The goal is to see markers and headers, not whole frames. The streaming engine comes next.

## Stop conditions
A write not acknowledged: stop at once. Stream reads that time out or fail are logged and do not prevent step 7 (stream stop), which is always sent unless the device disappears.

## Risk
Volatile FPGA registers, the same writes and order as the Windows driver. The card starts sending data at up to ~249 MB/s; we read at most 8 MiB and then stop the stream. The card is still behind the hub. That is acceptable for this short probe; any data loss only affects what we see.

## After the batch (offline, reads nothing from the card)
Scan the raw file for the three markers; check the C0 header checksum `(id + a + flags + 0xC0) & 0xFF` and the C1 trailer checksum `(id + b + c + d + 0xC1) & 0xFF` with matching ids; measure the payload length between C0 and C1 against 1920 × 1080 × 2 = 4,147,200 bytes; look at the first payload bytes for UYVY-like values (no 0x00/0xFF).

## Result (2026-11-19 23:09, transcript `captures/transcripts/2026-11-19-230951-stream.txt`)
- Guard passed. All 6 writes acknowledged, 0 refused, stream stop sent. Receiver still locked afterwards.
- EP 0x83: the first 56 reads returned full 64 KiB transfers (3,719,168 bytes, `captures/raw/2026-11-19-230951-batchF.raw`, git-ignored, SHA-256 prefix `e0108c1b994751ae`). The remaining 72 reads timed out: the stream stalled.
- **Framing confirmed on hardware** (offline scan):
  - The stream starts exactly with `00 FF FF C0` + header `01 01 00 C2`: checksum `(id + a + flags + 0xC0) & 0xFF` correct.
  - `00 FF FF C1` trailer `01 02 04 38 00`: id matches the header, checksum `(id + b + c + d + 0xC1) & 0xFF` correct. `c d` = 0x0438 = **1080**.
  - `00 FF FF 58` follows each C1: length 3220, then 3224 bytes. 48 kHz × 2 bytes × 2 channels / 60 = 3200: **audio-sized**.
  - Second unit: header `02 01 81 44`, trailer `02 02 14 38 11`, both checksums correct.
  - Video payload has **no 0x00 or 0xFF bytes** (min 7, max 212), consistent with limited-range video and no marker escaping.
- **Picture** (`docs/raw/batchF-unit2-colour-bars.png`, 514 lines of unit 2 as 1920-pixel UYVY lines): eight vertical **colour bars** (yellow, cyan, green, magenta, red, blue, grey, black) with horizontal glitches. The colours and geometry decode correctly as UYVY 4:2:2 at 3840 bytes per line. The glitches are lost data between the probe's one-at-a-time reads (units were 1.6 and 2.0 MB instead of 4,147,200 bytes).
- **Not the Mac's desktop.** Open question: either reg 0x08 = 3 selects an FPGA internal test pattern (the driver's log names that function `SetInterPattern`), or the FPGA generates bars because it gets no valid video from the receiver (output bus format IO 0x03/0x04, or an uninitialised VX8897 in the path). The stream stall after 56 transfers is also open (overflow from slow reads is the leading guess).

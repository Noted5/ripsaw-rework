# Lag measurement: does the card hold a frame? (read-only)

Status: tools built 2026-11-25, waiting for the Mac's HDMI to be connected to the Ripsaw.

**Sends nothing new:** `ripsawctl lagtrace` runs the normal approved session (bring-up guards, batch F stream). The only additions are timestamps on the host.

## Method
- **Mac side, `tools/latency/vsync-counter.swift`:**
  - draws a 32-bit frame counter full screen on the Ripsaw display, in the latency-clock cell layout that `rs_latency_decode` reads;
  - logs `MTLDrawable.presentedTime` for each counter value, i.e. when macOS put that frame on the display.
  - Checked on the side monitor: the presented times are exactly 16.667 ms apart, so they are refresh-aligned. `OBSERVED`
- **USB side, `ripsawctl lagtrace SECONDS OUT.csv`:** for each frame that shows the counter, it logs when the frame's first bytes arrived (header parsed; new `t_start_ns` in the assembler) and when it completed. Both are on the same host clock.
- **`tools/latency/lag-join.py`** joins the two files by counter value.

## How to read it
- **`first byte − presented` ≈ 0–3 ms:** the card sends lines as they arrive, with no frame buffer.
- **≈ 17 ms or more:** the card stores at least one whole frame before sending it.
- **`span`:** about 16 ms at 1080p60 if it is sent at line pace, shorter if it is sent in a burst from memory.

## Run 1 (2026-11-25 15:04, Mac HDMI to the Ripsaw)
- **The Mac now names the display "Ripsaw rework"** (1920 × 1080 at 60 Hz, reported as a TV), so our EDID works with the Mac too. `OBSERVED`
- **The Mac's output is HDCP-encrypted.** The session went straight to "protected", so 0 counter frames were captured, out of 1,189 presented. This is the known behaviour (macOS encrypts to the Ripsaw on every connect). `OBSERVED`
- So the Mac-referenced measurement can't run without changing the card's HDCP behaviour, and the project rules forbid working around HDCP. **Not pursued.**
- **Fallback with the console (no reference clock):** `lagtrace … --all` logs every frame's first-byte and completion times.
  - The gap between one frame's completion and the next frame's first byte separates the two cases:
    - about 0.7 ms (the vertical blank, 45 of 1,125 lines) means the card streams at line pace;
    - about 16.7 ms minus the span means it bursts from a buffer.
  - It doesn't measure the delay inside the card. It only shows how the card sends.

## Run 2 (2026-11-25 15:07, console at 1080p60, `captures/lag/2026-11-25-150713-console-all.csv`, sha256 e971c5cf31d22147…)
- **Captured:** 1,187 frames in 20 s; transcript `captures/transcripts/2026-11-25-150713-lagtrace.txt`, 0 refused. `OBSERVED`

  | Measure | p5 | median | p95 |
  |---|---|---|---|
  | **span** (first byte → complete) | 15.81 ms | **16.17 ms** | 16.63 ms |
  | **gap** (complete → next frame's first byte) | | **0.07 ms** | 0.93 ms |
  | period (complete → complete) | | 16.68 ms | |

- **Reading:**
  - Each frame takes as long to arrive as the source takes to send its active picture: 1,080 of 1,125 lines × 16.68 ms = 16.0 ms. The next frame starts almost at once.
  - So the card sends at the HDMI line pace, and **does not burst a stored frame**. At this hub's rate a burst would take about 10 ms. `OBSERVED` (timing)
- **Combined with the 2026-11-20 clock test** (Mac clock page → frame complete, minimum 31 ms):
  - That minimum is the Mac's own delay from drawing to scan-out (≥ 0) + the card's delay + about 16 ms of span.
  - So the card adds **at most about 15 ms** before the first line reaches USB. A full stored frame (16.7 ms) would have made the minimum at least about 33 ms. `INFERRED`
- **Conclusion:** the card does not hold a frame. Almost all of its share of the lag is the 16 ms it takes for the frame to arrive line by line, and OBS needs the whole frame. **There is no card-side lag to remove.** The remaining parts are OBS's render and display, which are outside the card. The planned "FPGA low-latency setting" search is not needed.

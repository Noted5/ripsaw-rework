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

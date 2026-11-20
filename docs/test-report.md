# Test report

All numbers measured on the real card (serial 201134600209), MacBook Pro (M1 Pro, macOS 27.2.1), card connected **through a GenesysLogic USB 3.1 hub shared with an Ethernet adapter**, source = the Mac's own HDMI output at 1920 × 1080 @ 60 Hz. Logs: `captures/raw/` (git-ignored, they include captured frames), transcripts: `captures/transcripts/`.

## Gate G2: PASSED (2026-11-20)
Criteria (PROMPT.md Phase 3): 10 minutes of continuous 1080p60 capture with a correct picture, zero dropped frames, zero USB errors, and clean stop/start 20 times in a row.

### 10-minute continuous capture
`ripsawctl run 600` (approved batches L/R, 32 × 64 KiB transfers in flight, user-interactive I/O thread), log `captures/raw/g2c-10min.log`:
| Measure | Result |
|---|---|
| Duration | 600.0 s |
| Frames delivered | **35,999 complete 1920 × 1080 UYVY frames, 60.00 fps** (599 of 600 seconds at exactly 60; second 1 = 59, start-up) |
| Incomplete / bad trailer / truncated / oversize | **0 / 0 / 0 / 0** |
| Frame-ID gaps (frames skipped by the card) | **0** |
| Ring drops (consumer too slow) | **0** |
| USB transfers | **2,285,939 OK, 0 timeouts, 0 errors** |
| Data | 149,811,298,304 bytes, **249.7 MB/s** |
| Longest interval between frames | **18.8 ms** (nominal 16.7 ms) |

### Stop/start cycles
`scripts/g2-cycles.sh 50 3` (each cycle: batch R start, 3 s capture, batch R stop), log `captures/raw/g2c-cycles50.log`: **50 / 50 cycles passed** (49 × 179 and 1 × 180 complete frames per 3 s, 0 gaps, 0 drops, 0 USB timeouts/errors).

### Picture
Frame 30 of the 10-minute run and a frame captured after the 50 cycles both show the Mac's desktop correctly (checked visually, 2026-11-20 03:17 and 03:30). Not yet done: a pixel-exact check against a known test pattern (e.g. SMPTE bars shown on the Mac) for colour range and chroma order.

### What it took (history, for the record)
| Change | Before | After |
|---|---|---|
| Stream started the real way (no FPGA reg 0x08 test switch) | colour bars | live picture |
| Driver's restart sequence with FX3 flush `14` (batch R) | after a restart every frame 32 KiB short | complete frames |
| Read transfers queued before FPGA work mode | 1 of 20 cycles stalled at start | 50 / 50 stream |
| Frame-ID arithmetic (card wraps 0xFF → 0x01) | 148 false "gaps" in 10 min | correct count |
| 32 × 64 KiB in flight (was 16 × 64 KiB) | 8 lost frames in 10 min, 2 lost in 1 of 50 cycles | 0 lost |
| Transfers > 64 KiB tried and rejected (decision 006) | 128/256 KiB: losses, then stall | — |

## Not tested yet
Direct-port operation, other modes (720p60, 1080p30, mode changes), HDMI unplug/replug, USB hot-unplug during capture, sleep/wake, 100 start/stop cycles with leak checks, latency, fuzzing, audio, HDMI pass-through.

## Cold bring-up with audio and pass-through (2026-11-20, after a USB replug)
- `scripts/ripsaw-up.sh` from the power-on state (P0 0x31, P1 0xCF, config P1 0x89): release, boardcfg, rxreset, EDID (262 steps, readback 0/256 differ), rxpower (36), vxmode, audiofmt, G1, G2 (117), G3 (8), C1 (reset + 16), M1, txup (T1–T3 = 111 writes, then T5 because the Lenovo's EDID has an HDMI block). **All OK, 0 refused, 3.5 s in total.** `OBSERVED`
- Then: receiver locked 1920 × 1080. `ripsawctl run 4`: 239/239 frames (59.6 fps), 0 incomplete, 0 USB errors. Audio side blocks 764,772 bytes, **L/R rms 846 (music)**. `OBSERVED`
- User confirmed after the cold bring-up: **Lenovo shows the picture and the headphones play the music.** `OBSERVED` by the user.

## OBS Studio plugin (2026-11-20)
- `scripts/install-obs-plugin.sh`: built `obs-ripsaw.plugin` (Mach-O arm64 only; links `@rpath/libobs.framework` from OBS.app plus system frameworks; libripsaw and libusb static), installed to `~/Library/Application Support/obs-studio/plugins/`, EDID added after the sha256 check, ad-hoc signed. A second run replaced the copy cleanly (idempotent). No sudo, no System Settings change. `OBSERVED`
- OBS 33.0.1 log: `[obs-ripsaw] loaded (libripsaw, arm64)` at start-up. After the user added the "Razer Ripsaw" source: state init → bring-up ("video: already up") → **state streaming, 1920x1080 UYVY 60p, 48 kHz stereo, 0.3 s after adding the source**. USB transcript `~/Library/Logs/obs-ripsaw/transcript-2026-11-20-141801.txt`: 193 OUT transfers, 0 refused. `OBSERVED`
- User: **picture and audio in OBS.** `OBSERVED` by the user.
- Not yet measured: end-to-end latency in OBS, a long OBS session, colour range/space correctness against a test pattern.

## Latency (2026-11-20)
**Capture latency, automated** (`ripsawctl latency 20`, `tools/latency/clock.html` full screen on the Ripsaw display; transcript `captures/transcripts/2026-11-20-142257-latency.txt`): 1,184 frames in 20 s, **1,184 decoded** (0 torn or missing). Time from the page drawing a timestamp (`requestAnimationFrame`, wall clock) to the frame being complete in libripsaw: **min 31.0 ms, median 48.0 ms, mean 49.5 ms, p95 65.0 ms, max 66.1 ms**. `OBSERVED`
This includes the Mac's own compositor and scan-out (the page draws before the frame is shown, typically 1–2 refreshes), the HDMI link, the card's whole-frame buffering and USB. Timestamps are whole milliseconds.

**End-to-end into OBS, screenshot** (user's Cmd-Shift-3 screenshot at 14:26:07, one sample): the clock on the Mac's main screen reads **14:26:07.297**, and OBS's preview of the Ripsaw source shows **14:26:07.210**. **End-to-end ≈ 87 ms**, under the 100 ms target. `OBSERVED` (one sample)
Conditions: OBS 33.0.1 canvas running at **30 fps** (status bar "30.00 / 30.00 FPS"), which alone can add up to 33 ms. The main-screen clock and the OBS preview each have up to one refresh of display uncertainty (±16.7 ms at 60 Hz). Still to do: more samples, and OBS at 60 fps.

**End-to-end into OBS at 60 fps** (OBS canvas 60.00 fps; three user screenshots at 14:28; main-screen clock vs OBS preview of the Ripsaw source), `OBSERVED`:
| screenshot | main screen | OBS preview | latency |
|---|---|---|---|
| 1 | 14:28:42.010 | 14:28:41.926 | 84 ms |
| 2 | 14:28:43.492 | 14:28:43.409 | 83 ms |
| 3 | 14:28:44.822 | 14:28:44.760 | 62 ms |
**Mean 76 ms, range 62–84 ms**, under the 100 ms target in every sample. Each reading has about ±17 ms of display-refresh uncertainty. For comparison, at 30 fps one sample read 87 ms.

**Re-measured with the unbuffered OBS source (2026-11-20, console source, slow-motion video).** The Mac can't be the source any more: its output is HDCP-encrypted, so it shows only the protected frame. Setup: Switch 2 dock → Ripsaw HDMI IN at 1080p60 (OBS log: "1920x1080 UYVY 60p", 3,600 frames/min, 0 ring drops). Ripsaw HDMI OUT → Lenovo T27i, the pass-through reference. OBS 33.0.1 runs a 60 fps canvas with the preview on the MacBook's screen. The user filmed both screens with an iPhone 16 Pro in Slo-mo at 240 fps (user-confirmed; the file is a 30 fps render, so one video frame = 1/240 s). The file is `captures/raw/lat2/IMG_1615.mov` (git-ignored, SHA-256 `8d042d7a…bb65ee`).
The console showed no clean cursor moves, so I timed two crossfades of the selected game's scrolling title. I measured the brightness of the title strip on each screen, frame by frame. `OBSERVED`:
| event | Lenovo onset / half-way | OBS onset / half-way | lag |
|---|---|---|---|
| title end → start | frame 433 / 433.5 | frame 444 / 444.5 | 11.0 frames = **46 ms** |
| title start → end | frame 169 / ~172.5 | frame ~181 / ~184.9 | ~12.4 frames = **52 ms** |
**OBS lag behind the pass-through: about 46–52 ms (mean ≈ 49 ms)**, down from the 62–84 ms (mean 76 ms) measured with the buffered source. That is about 25–30 ms less, consistent with dropping OBS's async frame buffering.
Caveats:
- The Lenovo has its own input lag, which this method subtracts, so the true end-to-end figure is a little higher by that amount (unknown, typically ~10 ms for an office monitor). `GUESSED`
- The render has some repeated frames (69 of 589), so each onset is uncertain by about ±1 frame (±4 ms).
- The two runs differ in method (screenshots of the Mac clock vs slow-mo against the pass-through) and in source. The comparison is indicative, not exact.

## Unplug / replug soak (2026-11-20, `ripsawctl session`, log `captures/transcripts/2026-11-20-143028-replug-soak-log.txt`)
One libripsaw session ran for 608 s while the user unplugged and replugged the card's USB and then the HDMI input. Each event, outage measured from the first error to streaming again (this includes the time the cable was out), `OBSERVED`:
- **Card USB: 15 recoveries, all successful**, each through a full cold bring-up from the power-on state (15 cold bring-ups logged). Outage 10.5–17.1 s. Typical sequence: "open failed" retries every 2 s while unplugged, then cold bring-up and streaming. 69 open attempts failed while the card was absent, as expected.
- **HDMI input: 16 recoveries, all successful.** The stream stalls, and after 2 s without frames the session restarts. Retries see "receiver not locked" until the Mac's signal is back (22 such attempts). Outage 2.5–7.1 s after detection.
- No crash, no hang, no manual restart. The session stopped cleanly at the end ("stop sequence: OK", state idle). 0 refused packets in the transcript, no sanitizer reports. 32 stream starts in total.
- Counts: 15 USB and 16 HDMI recoveries. The user confirms about 15–16 replugs of each, so **every replug recovered (100 %)**. The quality bar asks for 20 each: 5 USB and 4 HDMI replugs are still to do for the full count.

## 100 start/stop cycles, leak check (2026-11-20, `captures/transcripts/2026-11-20-145324-cycles100-leaks.txt`)
Release build (no sanitizers), `MallocStackLogging=1 leaks --atExit -- ripsawctl cycles 100`. Each cycle creates a libripsaw session, opens the card, runs the bring-up check, streams until at least 30 frames arrive, stops (approved stop sequence), closes and destroys the session. `OBSERVED`:
- **100/100 cycles streamed** (3,083 frames in total).
- Open file descriptors: **4 before, 4 after every 10 cycles, 4 at the end.**
- Threads: 1 before, then **2–3 at every checkpoint, not growing** (the extra thread or two belong to the system frameworks, not to the session; the session joins both of its threads on stop).
- Resident memory: 7.5 MB before, **12.2 MB from cycle 10 to cycle 100, flat** (allocator caching after the first cycle, no growth).
- **leaks: "0 leaks for 0 total leaked bytes."**

## Parser fuzz run (2026-11-20, `captures/transcripts/2026-11-20-145252-fuzz-30min.txt`)
`fuzz_stream 1800` (`tests/fuzz_stream.c`, ASan + UBSan). Targets: stream parser (random chunking), frame assembler, CEA/EDID HDMI-block check, latency-clock decoder. Seeds: synthetic complete frames, two real EP 0x83 stream captures, real captured audio. Mutations: bit flips, random and boundary bytes, inserted `00 FF FF C0/C1/58` markers, wild side-block lengths, truncation, deletion, splicing. **3,579,638 inputs in 30 min, no crash, no sanitizer report, exit 0.** `OBSERVED`
Limit: a mutation fuzzer without coverage feedback, because Apple clang ships no libFuzzer runtime. The target is written as `LLVMFuzzerTestOneInput`, so it can run under libFuzzer (Homebrew LLVM) or AFL++ later.

## Sleep / wake during a session (2026-11-20, `captures/transcripts/2026-11-20-153150-sleepwake-log.txt`)
One libripsaw session (`ripsawctl session`); the user put the Mac to sleep three times ( → Sleep, about 25 s each). Times from the session log and `pmset -g log`, `OBSERVED`:
| cycle | stall detected | Mac sleep | Mac full wake | streaming again | after wake |
|---|---|---|---|---|---|
| 1 | 15:32:43.8 | 15:32:46 | 15:33:13 | 15:33:17.8 | **4.8 s** |
| 2 | 15:33:37.6 | 15:33:40 | 15:34:05 | 15:34:11.2 | **6.2 s** |
| 3 | 15:34:25.6 | 15:34:28 | 15:34:50 | 15:34:54.2 | **4.2 s** |
- **Resumes on its own every time.** The HDMI signal drops about 2 s before the Mac sleeps (the display turns off first), and the 2 s frame-stall check catches it. During sleep and dark wake the retries report "receiver not locked". After full wake the Mac drives the Ripsaw display again and streaming restarts.
- The card **kept its USB power** through sleep (P0 stayed 0x71, "video: already up", no cold bring-up needed), on this setup with the hub and the Mac on AC power.
- The session stopped cleanly at the end (stop sequence OK, idle). 0 refused packets. 4 stream starts. 1 rejected frame and 11 frame-id gaps, all at the moments the signal dropped.

## Colour accuracy (2026-11-20, test pattern `tools/colour/pattern.html`, frame `captures/raw/2026-11-20-153700-colour.yuv`, analysis `tools/colour/analyse.py`)
Captured one 1080p frame of 8 colour bars and 8 grey patches (sRGB 0…255) and compared every patch's mean Y/Cb/Cr with four encodings, `OBSERVED`:
| encoding | RMS error |
|---|---|
| **BT.709 full range** | **2.80** |
| BT.709 limited | 9.92 |
| BT.601 full | 10.39 |
| BT.601 limited | 15.40 |
- Black/grey0 → Y 1.0, white/grey255 → Y 254.0, greys exactly neutral (Cb = Cr = 128.0). Primaries match BT.709 full within a few codes (e.g. red 55.5/106.5/254.0 vs 54.2/98.8/255.5). Values stop at 1 and 254 because 0x00 and 0xFF are reserved for the stream markers.
- Mid-greys read slightly low (grey128 → 116.5, grey64 → 56.0): a tone curve, most likely macOS colour management for the Ripsaw display's profile, not the card. The primaries' chroma rules out a matrix or range error.
- **Fix:** the OBS plugin assumed limited range by default. That would crush shadows below 16 and highlights above 235. The default is now **BT.709 full range** (`plugins/obs-ripsaw/src/plugin-main.c`). Reinstalled with `scripts/install-obs-plugin.sh`. Existing sources that never changed the setting pick up the new default.
- Side observation (user video, 2026-11-20): after the latency test the Lenovo shows a faint ghost of overlapping digits ("0/5/8" superimposed) in one digit-sized cell, over the colour pattern. The captured frame of the same signal has no such patch (every patch uniform within ±12 codes except at the edges), and over the 8.6 s video the ghost is static, not changing. It sits where the clock's fast-changing millisecond digit was drawn for many minutes. **Reading: temporary image retention in the Lenovo's LCD panel, not a capture or pass-through fault.** `INFERRED`, strong. It should fade with other content or with the monitor switched off for a while.

## Replug soak, part 2 (2026-11-20, `captures/transcripts/2026-11-20-154247-replug2-log.txt`)
- **Card USB: 6 recoveries, all automatic**, each with a cold bring-up. Outages 12.2–28.4 s, measured from the first error to streaming and including the time unplugged. One of the two long ones had a bring-up I/O error while the card was still enumerating (connector bounce), and the next retry succeeded.
- **HDMI: 4 recoveries, all automatic**, 4.7–7.0 s.
- 0 refused packets. Clean stop.
- **Totals over both runs: card USB 21/21, HDMI 20/20 recovered with no crash, hang or manual restart. The quality-bar target (20 each) is met.** `OBSERVED`

## Other video modes (2026-11-20, batch F2; logs `captures/transcripts/2026-11-20-174741-modes-log.txt` and `-175128-modes2-log.txt`)
**First run (before the fix):** the user switched the Ripsaw display between 60/30/50/25/24 Hz at 1920×1080. Frames kept flowing at the new rates, but the session did not notice a change that keeps the same frame size. The FPGA stayed on the 60p code, and at 50 Hz about one frame per second was rejected. Fix: the session re-reads the input mode every second while streaming and restarts in the new mode. The first retry after a stream ends now waits 0.3 s instead of 2 s.
**Second run (after the fix)**, `OBSERVED`:
| mode detected | seconds streamed | delivered fps (median) |
|---|---|---|
| 1920×1080 60p | 136 | 60 |
| 1920×1080 50p | 38 | 50 |
| 1920×1080 30p | 23 | 30 |
| 1920×1080 24p | 18 | 24 |
- Every change was detected ("input mode changed: … → …"), and **streaming resumed 0.63–0.65 s after detection**. Detection polls once a second, so a change is back within about 1.7 s, inside the 3 s target.
- **720p not tested:** no 1280×720 timing ever reached the receiver. macOS kept sending 1080p and scaled the desktop, even with "1280×720" chosen. 720p needs a source that really outputs 720p (for example a console). 480p/576p likewise.
- Interlaced modes are reported as unsupported and are never streamed (not exercised: the Mac does not send them).
- OBS plugin rebuilt and reinstalled with mode support (it takes width/height from each frame).

## 720p from a console (2026-11-20, log `captures/transcripts/2026-11-20-175636-console-log.txt`)
A games console on Ripsaw HDMI IN, its output set to 720p, while a libripsaw session ran, `OBSERVED`:
- The session logged `input mode changed: 1920x1080p 60 fps -> 1280x720p 60 fps: restarting` and resumed streaming **1280x720 UYVY 60p, 48 kHz stereo** with FPGA codes 5/0 (F2). 60 fps delivered, 0 USB errors.
- A saved 1280×720 frame, converted as BT.709 full range, shows the game's title screen with correct colours and geometry. **720p capture works.** No HDCP on this content.
- User: **the Lenovo (HDMI pass-through) shows the console's 720p picture with sound in its headphones.** `OBSERVED` by the user.

## HDCP / protected content (2026-11-20)
**Finding:** the receiver flags HDCP encryption in IO 0x6F bit 0 (the Windows driver's "Encrypted") and HDMI 0x05 bit 6 (Linux "HDCP encrypted content"). Today's transcripts hold 163 reads of HDMI 0x05 = 0xF0 (encrypted) and 14 of 0xB0 (clear) from the Mac. So for much of the day macOS HDCP-encrypted its output to the Ripsaw, the card's receiver decrypted it, and our pipeline (including OBS) delivered it. That is against the project rule; it was not intended. `OBSERVED`
**Fix:** `src/core/protect.c` + session. Encrypted input is checked before streaming and every 100 ms while streaming. When it is encrypted, the stream is stopped (approved stop sequence), card video and audio are never delivered, and a generated "PROTECTED CONTENT / HDCP" frame (own 5×7 font, no Razer bitmap) is delivered twice a second, state `protected`. When the encryption ends, capture resumes. Known limit: if encryption starts mid-stream, up to about 100 ms of card output can pass before the check.
**Test** (log `captures/transcripts/2026-11-20-180231-hdcp-log.txt`): with a session running, the user played a trailer in Safari on the Ripsaw display. At 18:03:29 the link renegotiated (stall). At 18:03:36 the session detected encryption → **state protected**. From then on the card-frame counter stayed frozen at 2,737 and the audio-frame counter at 2,291,827, while the generated frame was delivered at 2 fps (snapshot checked: dark frame with the text). `OBSERVED`
- After the trailer was closed, the input stayed encrypted for more than 2 minutes (session stayed protected, correctly). After an HDMI replug: "HDCP encryption ended: resuming" → **streaming at 18:10:30.8**, then **0.4 s later encrypted again** → protected. macOS switched HDCP back on as soon as the link came up. 21 card frames were delivered in that window. The 100 ms check limits any encrypted leak to at most a few frames. Resume works. On this Mac, HDCP is on most of the time, so Mac capture is mostly blocked, as the rule requires. `OBSERVED`
- With Safari and Spotify quit (checked: neither running), after another HDMI replug: clear for about 50 ms (streaming 18:11:44.540), then **encrypted again** (protected 18:11:44.590). **macOS enables HDCP for this display on every connect, whatever apps are running.** With the rule enforced, the Mac's desktop cannot be captured on this setup. Sources without HDCP (the console test) capture normally. `OBSERVED`

## 30-minute OBS session (2026-11-20, console at 1080p60, OBS log `~/Library/Application Support/obs-studio/logs/2026-11-20 18-23-09.txt`, per-minute counters from the plugin)
18:27:51–19:08 (40 min), `OBSERVED`:
- **Pass-through (Lenovo): perfect** (user).
- Ring drops 0 and USB errors 0 in every minute. Frame rate 59.9–60.0 between incidents.
- **Rejected frames: 0–12 per minute** (incomplete frames). **6 stream stalls** (18:47, 18:54 ×2, 19:00, 19:06, 19:08): a bulk transfer timed out with 48 KiB of 64 KiB, the next brought nothing, and the session restarted about 2.7 s later. The user saw these as short picture and audio drops. **The 30-minute zero-drop bar is not met with this source.**
- The user found the OBS delay uncomfortable for playing.
**Diagnosis so far** (`captures/transcripts/2026-11-20-191040-poll-*-log.txt`): three 2-minute runs with in-stream register polling all off, HDCP polling only, and mode + TX polling only each had **one stall and about 10 missing frames**. **Polling is not the cause.** A 60 s `run` gave 3,593 frames OK, **6 incomplete** frames 830–1034 lines long (whole lines missing, trailer valid), 0 USB errors. The clean 10-minute run (G2) and all other runs used the **Mac** as source, so the losses come with the console's signal. Hypotheses, none confirmed: 59.94 Hz vs 60.00 Hz timing, the console's audio/infoframe traffic, bandwidth through the USB hub. The Windows driver has its own detect-and-restart routine for short frames, so this card may misbehave with some sources on Windows too.
**Changes:** stall detection 2 s → 0.5 s (with the 0.3 s quick retry, a stall costs about 1.2 s instead of about 2.7 s). The OBS source is now **unbuffered** (`obs_source_set_async_unbuffered`), so frames are shown on arrival for lower latency (to be re-measured).
- **First cold bring-up through the C code** (`ripsawctl up` via `scripts/ripsaw-up.sh`, 2026-11-20 19:26, after moving the card to a second hub): all 14 steps OK, including pass-through with HDMI audio. `OBSERVED`
- **Hub test:** the card on a different hub with nothing else attached, linked at SuperSpeed (5 Gb/s), console at 1080p60, `ripsawctl run 120` (`captures/transcripts/2026-11-20-192633-hub2-log.txt`): 3 incomplete frames + 1 oversize frame, then a **stall at about 56 s** (16 consecutive transfer timeouts ended the run). **The losses follow the console source, not the hub.** `OBSERVED`
- **Console at 720p** (`captures/transcripts/2026-11-20-192929-console720-log.txt`): 150 s, 8,999 frames at 60 fps, **8 rejected frames, no stall**, 0 USB errors, audio fine. At less than half the data rate the rejected-frame rate (about 3/min) is about the same as at 1080p. **Data rate is not the cause.** The occasional broken frames come with this console's signal. Stalls are too rare to tell apart in 2.5 min. `OBSERVED`
- **Raw-stream analysis** (`captures/raw/2026-11-20-193401-console720.raw`, 30 s, 1,778 units): parser clean (0 stray markers, 0 truncated, 0 bad trailers). **6 units with the wrong line count** (482, 464, 666 lines short; 848, 942, 1338 lines long), all with a valid trailer, and **all with trailer byte `c` bit 4 (0x10) set**, which normal frames never have. The card marks mis-framed units itself. Over-long units suggest a missed frame-start pulse, short ones an extra one, i.e. sync errors in the incoming signal. `OBSERVED` / `INFERRED`
- **Batch P2 applied** (HDMI 0x9D 1 → 0 on lock; reads 0x00 afterwards): console 720p, 5 min: 12 rejected (2.4/min), 0 stalls, 0 USB errors, parser clean. Before: 3.2/min. **No clear improvement.** Kept because it matches ADI and the driver. `OBSERVED`
- **Cable ruled out:** the user confirms the console dock and the Mac used **the same HDMI cable** into the Ripsaw. Mac: 0 broken frames in 10 min. Console dock: 2–5 broken frames per minute, at 1080p and 720p, on two hubs, with and without polling, with and without P2. **Conclusion: the losses come with this console dock's HDMI output.** One possibility (not tested): a newer transmitter sends packets or timing details that this 2010-era HDMI 1.4 receiver handles imperfectly. The card flags the affected units itself, and libripsaw drops them (OBS repeats the previous frame for 1/60 s). Stalls recover in about 1.2 s. `OBSERVED` / `INFERRED`

## System-wide camera via OBS Virtual Camera (Phase 5, 2026-11-20)
Route: OBS's own Camera Extension, fed by the obs-ripsaw source (decision 011). We could not sign our own extension because the System Extension capability needs a paid or Developer ID membership. `OBSERVED`:
- `systemextensionsctl list`: `com.obsproject.obs-studio.mac-camera-extension (33.0.1)` went from `[activated waiting for user]` to **`[activated enabled]`** after the user approved it in System Settings. The approval is logged in `docs/system-changes.md`.
- `system_profiler SPCameraDataType` and the AVFoundation device list show **"OBS Virtual Camera"**, offering 1920×1080 at 60 fps.
- OBS log: "Camera Extension activated successfully", "Virtual Camera Start". The Razer Ripsaw source was streaming 1080p60 from the console.
- **QuickTime Player / Photo Booth show the console picture through OBS Virtual Camera** (user-confirmed).
- Not tested: Zoom and Safari (WebRTC). They use the same macOS camera API, so they are expected to work, but this is `INFERRED`. My own ffmpeg recording from the camera stalled, likely on a camera-permission prompt for the terminal, so there is no frame-rate measurement through the virtual camera.
- Video only: audio stays in OBS.

## Hub comparison with the console dock (2026-11-20, OBS, 1080p60) `OBSERVED`
The user reported fewer audio stutters and frame drops on the first USB hub. Counters from OBS's once-a-minute stats lines are below. A "streaming minute" is a stats interval with at least 3,000 new frames. Missing frames are counted as frame-ID gaps.
| run | hub | streaming min | missing frames | per min | stalls (restart) | per min |
|---|---|---|---|---|---|---|
| 18:27–19:09 (30-min run) | 1st (GenesysLogic, shared with Ethernet) | 41 | 109 | 2.66 | 8 | 0.20 |
| 19:52–20:27 | 2nd (its own hub, nothing else attached) | 31 | 236 | **7.61** | 9 | 0.29 |
| 23:06–23:23 | 1st, back again | 17 | 9 | **0.53** | 2 (one 4 s after start) | 0.12 |
- **The hub matters.** The second hub had about 3–14 times more missing frames per minute than the first hub. This confirms the user's observation, and corrects the earlier "hubs ruled out" note, which compared only the kind of loss, not the rate.
- Caveats: the 18:27 run used the older 2 s stall threshold and came before P2. The console and its content differed between runs (menus vs gameplay). The newest run is short (17 min). The ordering hub 1 < hub 2 holds in both hub-1 runs.
- Not yet at zero, even on the first hub (0.5 missing frames per minute, a stall every ~8 min). A direct USB 3 port would be the next comparison; this Mac only has USB 2.0 direct, which is too slow.

## Datasheet audit and bring-up timing (2026-11-20) `OBSERVED`
Prompted by the board photo and the ADI documents the user supplied:
- **ADV7604 vs ADI "Register Settings Recommendations" Rev 2.5, HDMI mode:** all 11 HDMI-map values (0x0D, 0x3D, 0x3E, 0x4E, 0x57, 0x58, 0x8D, 0x8E, 0x93, 0x94, 0x96) and CP 0xCF are set. The batch P read before power-up showed 0x4E/0x8D/0x8E already at the ADI values, so the batch skipped them as no-ops. The Windows driver writes the same two ADI tables (image addresses 0x74cb8 and 0x7c920, written by `0x41a64`). The TMDS PLL gear (§1.2.9) is P2. Nothing missing. The equaliser is not a lever for the dock drops.
- **ADV7513 required fixed registers** (0x98 = 03, 0x9A = E0, 0x9C = 30, 0x9D = 61, 0xA2 = A4, 0xA3 = A4, 0xE0 = D0): all in T1. 0xF9 = 0x9C, not the usual 0x00/0x7C, as in the Windows driver: it moves the transmitter's fixed I²C address away from 0x7C, which on this board is the ADV7604's InfoFrame map.
- **Cold bring-up USB time:** 0.84 s for about 1,100 packets (`captures/transcripts/2026-11-20-192633-up.txt`). The largest parts are the EDID load (259 writes, 0.09 s), EDID verify (256 reads, 0.16 s), monitor EDID via TX (128 reads, 0.08 s) and GL730 init (115 writes, 0.04 s). About 0.3 ms per I²C operation. Multi-byte I²C writes (the driver has `HAL_I2CWriteBlock`) would save at most about 0.15 s, which is not worth a new packet format. The rest of the user-visible start time is the receiver locking to the source.

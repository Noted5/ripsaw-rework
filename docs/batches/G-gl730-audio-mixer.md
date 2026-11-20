# Batch G: GL730 audio mixer (proposal)

Status: **G1 approved and sent (2026-11-20 03:43): the GL730 answers. G2 waiting for the user's approval.**

## Finding (2026-11-20)
- Batch A (FPGA reg 0x07 := 0x0F) took effect (read back 0x0F), but the audio side blocks stay empty.
- The driver's audio-change handler (`CRXADV7604::ProcessHdmiAudioChanged`, `0x50ac8`) talks to an **audio mixer** object at device `+0xA0` ("currentSampleRate / mixerSampleRate"). Its registry path is `...\Parameters\GL730`; the Ripsaw INF sets, under "Audio mixer setting": `ANALOG_INPUT` = 0 (line), `PC_GAME_VOLUME` = 1, `PC_EXTERNAL_VOLUME` = 2, `TX_GAME_VOLUME` = 3, `TX_EXTERNAL_VOLUME` = 4. "PC" = the USB capture audio, "TX" = the HDMI pass-through output.
- The mixer ("GL730") is an I²C chip at **0x94** (wire 0x4A), bus 0 (`0x3c520` write, `0x3c564` read). Its reset is **PCA9539A port 1 pin 7, active low** (`0x3bc68` pulses it 1 → 0 → 1 with 5 ms steps; disassembly at 0x3bc96–0x3bd01).
- **Our approved V1 leaves pin 1.7 at 0, so the GL730 is held in reset.** `INFERRED`: HDMI audio goes receiver I2S → GL730 → FPGA (and → pass-through), so nothing reaches the FPGA. This may also be part of why the pass-through is dark.
- Object creation depends on DevConfig bit 2 (the unread hardware-info byte, decision 003). The reads in G1 will show whether the chip is there (an absent chip does not answer).

## Driver init sequence (emulated, `tools/ghidra/EmuGl.java`, INF registry values supplied)
1. PCA9539A port 1 pin 7: 1, wait 5 ms, 0, wait 5 ms, 1.
2. 90 table writes (register=value, hex): 06=f1 07=df 08=3f 09=50 0a=53 0b=00 0c=00 0d=15 0e=00 0f=15 10=00 11=15 12=00 13=06 14=00 15=00 16=00 17=00 18=00 19=00 1a=00 1b=00 1c=00 1d=00 1e=00 1f=00 20=00 21=00 22=00 23=00 24=00 25=00 26=00 27=7f 28=00 29=00 2a=3f 2b=00 2c=00 2d=3f 2e=00 2f=00 30=3f 31=00 32=00 33=00 34=18 35=3f 36=3f 37=3f 38=3f 39=3f 3a=3f 3b=3f 3c=3f 3d=3f 3e=3f 3f=3f 40=3f 41=3f 42=3f 43=3f 44=3f 45=3f 46=3f 47=3f 48=3f 49=3f 4a=3f 4b=3f 4c=3f 4d=3f 4e=3f 4f=3f 50=3f 51=3f 52=3f 53=3f 54=3f 55=aa 56=3f 57=3f 58=3f 59=3f 5a=3f 5b=3f 5c=3f 5d=3f 5e=00 5f=00 
3. bit field reg 0x0B bits 1–3 := 4; writes 06=00 07=06 08=3E 0C=00 0D=10 0E=24 0F=90 11=90 12=99; bit field reg 0x34 bit 5 := 1.
4. Analog input = line: bit fields reg 0x14 bit 7 := 0, bit 3 := 0.
5. Volumes: 47=01 48=01 (PC game), 45=02 46=02 (PC external), 4F=03 50=03 (TX game), 4D=04 4E=04 (TX external).
6. 37=20 38=20 15=08 16=08; bit fields reg 0x14 bit 4 := 0, bit 0 := 0.
7. Read-back of registers 0x00–0x7F **except 0x04 and 0x62–0x7D** (the driver skips them).

## Proposal, step 1 (for approval now)
**G1: release the GL730 reset** (output port 1 is 0x4F after V1):
| Packet | Meaning |
|---|---|
| `01 74 01 03 CF` | pin 1.7 := 1 |
| wait 5 ms | |
| `01 74 01 03 4F` | pin 1.7 := 0 (same bytes as the approved V1-a) |
| wait 5 ms | |
| `01 74 01 03 CF` | pin 1.7 := 1 (reset released) |
Guard: output P1 = 0x4F and config P1 = 0x09.

**R7: GL730 read pattern**: `02 4A 01 01 RR` for RR in 0x00–0x7F **except 0x04 and 0x62–0x7D**, exactly the set the driver itself reads back.

## Step 2 (later, for separate approval)
**G2:** steps 2–6 above as exact packets (111 writes, plus 6 bit-field writes computed from the R7 reads), with a guard on the values read.

## Risk
G1 is the driver's own reset pulse on a volatile GPIO. R7 reads only registers the driver reads.

## G1 result (2026-11-20 03:43, `captures/transcripts/2026-11-20-034318-glreset.txt`)
- Guard passed (output P1 0x4F, config P1 0x09); pulse 1 → 0 → 1 sent; output P1 now 0xCF.
- **The GL730 answers** at 0x94 (reg 0x00 = 0x00). All 99 R7 registers read (`docs/raw/gl730-after-reset-2026-11-20.txt`), 0 refused, 0 writes. Power-on defaults include volumes 0x45–0x50 = 0x3F.
- A 3 s capture right after: video perfect, **audio side blocks still empty**. So the mixer needs its configuration.

## G2: exact packets for approval (117)
Plain writes are sent exactly as the driver does (none skipped). The 6 bit-field writes act on registers already written earlier in this same sequence, so their values are fixed and do not depend on what the chip held before. No packet touches 0x04 or 0x62–0x7D.
```
  0 01 4a 01 06 f1  write
  1 01 4a 01 07 df  write
  2 01 4a 01 08 3f  write
  3 01 4a 01 09 50  write
  4 01 4a 01 0a 53  write
  5 01 4a 01 0b 00  write
  6 01 4a 01 0c 00  write
  7 01 4a 01 0d 15  write
  8 01 4a 01 0e 00  write
  9 01 4a 01 0f 15  write
 10 01 4a 01 10 00  write
 11 01 4a 01 11 15  write
 12 01 4a 01 12 00  write
 13 01 4a 01 13 06  write
 14 01 4a 01 14 00  write
 15 01 4a 01 15 00  write
 16 01 4a 01 16 00  write
 17 01 4a 01 17 00  write
 18 01 4a 01 18 00  write
 19 01 4a 01 19 00  write
 20 01 4a 01 1a 00  write
 21 01 4a 01 1b 00  write
 22 01 4a 01 1c 00  write
 23 01 4a 01 1d 00  write
 24 01 4a 01 1e 00  write
 25 01 4a 01 1f 00  write
 26 01 4a 01 20 00  write
 27 01 4a 01 21 00  write
 28 01 4a 01 22 00  write
 29 01 4a 01 23 00  write
 30 01 4a 01 24 00  write
 31 01 4a 01 25 00  write
 32 01 4a 01 26 00  write
 33 01 4a 01 27 7f  write
 34 01 4a 01 28 00  write
 35 01 4a 01 29 00  write
 36 01 4a 01 2a 3f  write
 37 01 4a 01 2b 00  write
 38 01 4a 01 2c 00  write
 39 01 4a 01 2d 3f  write
 40 01 4a 01 2e 00  write
 41 01 4a 01 2f 00  write
 42 01 4a 01 30 3f  write
 43 01 4a 01 31 00  write
 44 01 4a 01 32 00  write
 45 01 4a 01 33 00  write
 46 01 4a 01 34 18  write
 47 01 4a 01 35 3f  write
 48 01 4a 01 36 3f  write
 49 01 4a 01 37 3f  write
 50 01 4a 01 38 3f  write
 51 01 4a 01 39 3f  write
 52 01 4a 01 3a 3f  write
 53 01 4a 01 3b 3f  write
 54 01 4a 01 3c 3f  write
 55 01 4a 01 3d 3f  write
 56 01 4a 01 3e 3f  write
 57 01 4a 01 3f 3f  write
 58 01 4a 01 40 3f  write
 59 01 4a 01 41 3f  write
 60 01 4a 01 42 3f  write
 61 01 4a 01 43 3f  write
 62 01 4a 01 44 3f  write
 63 01 4a 01 45 3f  write
 64 01 4a 01 46 3f  write
 65 01 4a 01 47 3f  write
 66 01 4a 01 48 3f  write
 67 01 4a 01 49 3f  write
 68 01 4a 01 4a 3f  write
 69 01 4a 01 4b 3f  write
 70 01 4a 01 4c 3f  write
 71 01 4a 01 4d 3f  write
 72 01 4a 01 4e 3f  write
 73 01 4a 01 4f 3f  write
 74 01 4a 01 50 3f  write
 75 01 4a 01 51 3f  write
 76 01 4a 01 52 3f  write
 77 01 4a 01 53 3f  write
 78 01 4a 01 54 3f  write
 79 01 4a 01 55 aa  write
 80 01 4a 01 56 3f  write
 81 01 4a 01 57 3f  write
 82 01 4a 01 58 3f  write
 83 01 4a 01 59 3f  write
 84 01 4a 01 5a 3f  write
 85 01 4a 01 5b 3f  write
 86 01 4a 01 5c 3f  write
 87 01 4a 01 5d 3f  write
 88 01 4a 01 5e 00  write
 89 01 4a 01 5f 00  write
 90 01 4a 01 0b 08  bits 1..3 := 4 (0x00 -> 0x08)
 91 01 4a 01 06 00  write
 92 01 4a 01 07 06  write
 93 01 4a 01 08 3e  write
 94 01 4a 01 0c 00  write
 95 01 4a 01 0d 10  write
 96 01 4a 01 0e 24  write
 97 01 4a 01 0f 90  write
 98 01 4a 01 11 90  write
 99 01 4a 01 12 99  write
100 01 4a 01 34 38  bits 5..5 := 1 (0x18 -> 0x38)
101 01 4a 01 14 00  bits 7..7 := 0 (0x00 -> 0x00)
102 01 4a 01 14 00  bits 3..3 := 0 (0x00 -> 0x00)
103 01 4a 01 47 01  write
104 01 4a 01 48 01  write
105 01 4a 01 45 02  write
106 01 4a 01 46 02  write
107 01 4a 01 4f 03  write
108 01 4a 01 50 03  write
109 01 4a 01 4d 04  write
110 01 4a 01 4e 04  write
111 01 4a 01 14 00  bits 4..4 := 0 (0x00 -> 0x00)
112 01 4a 01 14 00  bits 0..0 := 0 (0x00 -> 0x00)
113 01 4a 01 37 20  write
114 01 4a 01 38 20  write
115 01 4a 01 15 08  write
116 01 4a 01 16 08  write
```
(`01 4A 01 RR VV` = I²C write to GL730 0x94, register RR, value VV.)

Guard: GL730 answers (reg 0x00 readable) and PCA9539A output P1 = 0xCF (reset released). Stop at the first unacknowledged write.

After G2: `ripsawctl run 3` with the side-block bytes saved; decode as 48 kHz stereo and check against what the Mac plays. Also look at the Lenovo on HDMI OUT (the TX volumes are part of G2).

## G2 result (2026-11-20)
- Sent: all 117 writes acknowledged (`captures/transcripts/2026-11-20-034708-glinit.txt`). Readback of 0x05–0x61 matches the G2 table (`captures/transcripts/2026-11-20-035045-gl730dump.txt`). `OBSERVED`
- Audio bytes now flow: 572,772 side-block bytes in 3 s (190.9 kB/s, about 48 kHz × 2 ch × 16 bit). Before G2 there were none. `OBSERVED`
- Format: 16-bit little-endian, stereo interleaved. Odd bytes are only 0x00/0xFF, so the samples are small signed values. `OBSERVED`
- Content: noise of ±2 LSB only, with no 1 kHz component, while the Mac played a 1 kHz tone to "Razer Ripsaw" (HDMI, 48 kHz). The receiver showed TMDS lock and HDMI mode. `OBSERVED`. The noise looks like an idle ADC (the analog/"external" input), not digital HDMI silence, which would be exact zeros. `INFERRED`

## Why the volumes are probably wrong: registry key mismatch
- The INF writes `ANALOG_INPUT` and the four `*_VOLUME` values under `...\AVMU3\Parameters\Ripsaw`. `OBSERVED` (`Ripsawx64.inf` lines 132–136)
- The driver's GL730 init reads them from a different, hard-coded key: `...\AVMU3\Parameters\GL730`. `OBSERVED` (UTF-16 string at file offset 0x4c420 in the .sys; GL730 init decompile)
- When the read fails, the registry helper stores 0 in the output (`RtlQueryRegistryValues` < 0 → `*out = 0`). The volume setter then writes the value back to the GL730 key, so it stays 0 from then on. No other file in the package mentions these names. The property page only handles the external input selector. `OBSERVED` (decompile, string scan)
- So on Windows the four volume register pairs are written with **0x00**, not 1/2/3/4. `INFERRED`, strong. The register map also fits 0x3F = "mute/min" (the init first sets every gain register to 0x3F, then sets the chosen paths), so 0x00 is probably full level. `INFERRED`

## G3 (approved by the user 2026-11-20, sent): volumes to the Windows effective value 0x00
Eight exact writes:
```
01 4a 01 47 00   PC game volume, L
01 4a 01 48 00   PC game volume, R
01 4a 01 45 00   PC external volume, L
01 4a 01 46 00   PC external volume, R
01 4a 01 4f 00   TX game volume, L
01 4a 01 50 00   TX game volume, R
01 4a 01 4d 00   TX external volume, L
01 4a 01 4e 00   TX external volume, R
```
Guard: as G2 (GL730 answers, PCA9539A P1 = 0xCF). Undo: the G2 entries for these registers (values 01/02/03/04) are already on the allowlist.
Test after: play the 1 kHz tone, `ripsawctl run 3` with `RS_SIDE_FILE`, then a Goertzel check at 1 kHz. Also look at the Lenovo (TX volumes).

## G3 result (2026-11-20)
- Sent: 8/8 writes acknowledged, 0 refused (`captures/transcripts/2026-11-20-035246-glvol.txt`). `OBSERVED`
- Capture with the 1 kHz tone playing (`captures/transcripts/2026-11-20-035246-run.txt`): still only noise, now rms 1.0 LSB (was 0.7), range -3..+4, no 1 kHz peak (Goertzel 1000 Hz 0.006, the same as nearby frequencies). `OBSERVED`
- The slightly higher noise fits 0x00 = more gain on an analog (idle) input. `INFERRED`, weak.
- Receiver side, read back: IO 0x15 = 0xA0 (audio output pins not tristated), HDMI 0x03 = 0x18 (I2S, 24-bit). So the ADV7604 should be driving I2S. `OBSERVED` (register values), `INFERRED` (meaning, from ADI/Linux docs).
- Conclusion: the GL730 → FPGA → USB path carries samples, but the HDMI audio does not reach it, or is not mixed in. Volume alone is not the cause. Next: tell the paths apart with a signal on the card's analog input, then trace the I2S routing (GL730 input select, FPGA reg 0x07).

## After G3: where the HDMI audio stops (static + read-only, 2026-11-20)
Receiver, read during the tone (`captures/transcripts/2026-11-20-035638-rxaud-*.txt`), `OBSERVED` values, meaning from the Linux adv7604 driver:
- HDMI 0x04 = 0xAB: audio PLL locked (bit 0), no AV mute (bit 6 = 0).
- HDMI 0x18 = 0x31: audio sample packets detected (bit 0).
- HDMI 0x1A = 0x40: audio mute bit 4 clear (unmuted).
- IO 0x65 = 0x86: mute bit 6 clear.
- CTS 148,500, N 6,144 (48 kHz). IO 0x15 = 0xA0 is the value Linux uses for "digital input, pins not tristated".
- HDMI 0x01/0x02 low bits = 0. This equals what the driver's audio-interface setter (`0x41428`) writes for PCM ("mode 4"). HDMI 0x03 = 0x18 (I2S, 24-bit).
So the receiver sends unmuted 48 kHz I2S. `INFERRED`, strong.

Driver checks against our state, `OBSERVED` in decompile:
- `CLFE3::SetAudioInputFormat` only writes FPGA 0x07 (0x0F = little-endian). Same as ours.
- The GL730 sample-rate field (reg 0x12 low nibble: 7/8/9 = 32/44.1/48 kHz) is kept in step with the receiver by `ProcessHdmiAudioChanged`. The rate table at VA 0x76610 maps 48.0 kHz to code 3, which means nibble 9. We have 0x99, which is correct.

**New lead: a TI TLV320AIC3101 codec at 8-bit address 0x30, probably on I²C bus 1.**
- `CRXADV7604::TI3101Init` (`0x40d58`) runs when DevConfig byte 0x13 bit 0 is set. A blank DevConfig byte becomes 3, which has bit 0 set.
- It resets the codec through **PCA9539A port 0 pin 5** (1 → 0 → 1, 10 ms). Earlier this pin was labelled "AT88-related"; that label was a guess and is now doubtful.
- It then writes codec page 0. **The PLL values have a branch for USB PID 0x0D00 (the Ripsaw):** reg 3 = 0x91, 4 = 0x10, 5 = 0, 6 = 0. These are followed by regs 0x0B, 0x08, 0x09, 0x0C, 0x15, 0x18, a routing helper `0x41b9c` (×2), and 0x0F/0x10. `OBSERVED`
- Its I²C bus comes from field `+0x11c`. The constructor sets it to 1, and the code clears it to 0 only when DevConfig byte 0x12 = 0. The VX8897 already answers at 0x30 on bus 0, so a codec at the same address must be on bus 1. `INFERRED`
- The codec is never initialised in our bring-up. It may supply the audio clocks or the "external" input. `GUESSED`
- Proposed next step (read-only, needs approval as a new read pattern): **R8**: `04 18 01 01 RR`, bus-1 write-then-read at 0x30, RR = 0x00–0x6D (AIC3101 page 0). It tells us whether the codec exists and what state it is in. Then the TI3101 init would be emulated (like EmuGl) and proposed as an exact batch.

## R8 and music test (2026-11-20)
- R8, approved: the first bus-1 read `04 18 01 01 00` was accepted by EP 0x01, but **no reply came on EP 0x81 (timeout after about 1.1 s)**. I stopped after that one read. A bus-0 read straight afterwards (FPGA reg 0x00 = 0x64) worked, so the card was unaffected (`captures/transcripts/2026-11-20-040116-r8-codec.txt`, `-040121-after-r8.txt`). `OBSERVED`
  - Meaning: the FX3 answers a NAKed I²C read with no reply at all (seen on bus 0 before the receiver reset, protocol spec §2). So most likely **nothing answers at 0x30 on bus 1**, and the Ripsaw has no TI3101 there (or bus 1 is not wired). `INFERRED`
- Music test: the user played Spotify to "Razer Ripsaw". 5 s capture, 299/299 frames OK: audio is still noise only, rms 1.0 LSB in every 0.5 s window, range -3..+4. L and R are independent (equal in only 33 % of samples), with a small DC offset (+0.5). This looks like two idle ADC channels. HDMI audio is not in the stream. `OBSERVED`
- User observations: HDMI pass-through to the Lenovo is still dark after G2/G3. The card's LED stays solid red all the time. We have never written the driver's LED/PWM registers (FPGA 0x80–0x89, `HardwareInit`).

## After T5: pass-through audio silent too (user, 2026-11-20)
- With the ADV7511 in HDMI mode and audio packets on (T5), the Lenovo's headphones stay silent while Spotify plays to "Razer Ripsaw". `OBSERVED`. The TX does measure a valid 48 kHz audio clock (CTS 148,501). So the board's I2S bus is clocked, but the samples carry no music. Both GL730 outputs, "PC" (USB) and "TX" (pass-through), are silent. `OBSERVED` + `INFERRED`
- Three GL730 dumps taken while the music played are identical (`captures/transcripts/2026-11-20-13*-gl730-play*.txt`). There is no level meter or status register in the readable range. `OBSERVED`

### Gain-register layout and an open question about its meaning
GL730 0x3D–0x5D look like an output × input gain matrix of L/R pairs. `INFERRED` from the driver's names and the layout:
| block | pairs | driver names |
|---|---|---|
| 0x3D–0x44 | 4 pairs | (none; all 0x3F) |
| **0x45–0x4C** | 45/46, 47/48, 49/4A, 4B/4C | PC external, PC game, ?, ? |
| **0x4D–0x54** | 4D/4E, 4F/50, 51/52, 53/54 | TX external, TX game, ?, ? |
| 0x56–0x5D | 4 pairs | (none; all 0x3F) |
The driver writes only the four named pairs. The init table first sets **every** pair to 0x3F. Two readings fit what we have seen:
- (a) **0x3F = mute**, 0x00 = full: then only "external" and "game" can sound, and "game" (HDMI?) is silent for another reason.
- (b) **0x3F = full**, 0x00 = mute: then G3 muted the named paths, and the unnamed inputs (49/4A, 4B/4C) sit at full level. The HDMI audio could be on one of those and still not arrive.
The noise rose only slightly after G3 (rms 0.7 → 1.0), which does not settle it. The decisive measurement is cheap: change one pair and measure the capture noise.

## G4 (proposed): diagnostic, PC path only, measured from the USB capture (no listening needed)
Each step: write → `ripsawctl run 3` with `RS_SIDE_FILE` while music plays → RMS and spectrum → next step. Everything returns to the current state at the end.
```
step 1  (gain meaning)   01 4a 01 45 3f, 01 4a 01 46 3f    PC external := 0x3F   (value the driver writes in its init)
        restore          01 4a 01 45 00, 01 4a 01 46 00    (G3 values, already approved)
step 2  (unnamed input)  01 4a 01 49 00, 01 4a 01 4a 00    PC input 3 := 0x00
        restore          01 4a 01 49 3f, 01 4a 01 4a 3f    (G2 values, already approved)
step 3  (unnamed input)  01 4a 01 4b 00, 01 4a 01 4c 00    PC input 4 := 0x00
        restore          01 4a 01 4b 3f, 01 4a 01 4c 3f    (G2 values, already approved)
```
- Step 1: if the noise disappears, 0x3F = mute, reading (a). If it grows, 0x3F = more gain, reading (b).
- Steps 2/3: if either brings the music into the capture, that input is the HDMI path. If 0x00 there turns out to mean mute (reading b), the restore puts it back at once.
- Label: steps 2/3 write values the driver never writes to those registers (`GUESSED` experiment). It is volatile mixer state, no flash, restored within seconds. A GL730 reset (G1) also clears it.

## G4 result (approved by the user 2026-11-20, sent; `captures/transcripts/2026-11-20-133615-g4-*.txt`)
All 12 writes acknowledged, 0 refused. Every probe was restored and read back. Music played to "Razer Ripsaw" throughout. Video was 179/179 frames in every capture. Capture audio (16-bit LE stereo, 3 s each), `OBSERVED`:
| step | change | L rms | range | mean |
|---|---|---|---|---|
| baseline | (G3 state) | 1.0 | −3..+4 | +0.44 |
| 1 | PC external 0x45/46 := 0x3F | **0.0** | **0..0** | 0.00 |
| 2 | PC input 3 0x49/4A := 0x00 | 1.0 | −3..+4 | +0.44 |
| 3 | PC input 4 0x4B/4C := 0x00 | 1.0 | −3..+4 | +0.44 |

Conclusions:
- **0x3F = mute, 0x00 = full level** (reading a). `OBSERVED`, step 1.
- **The faint noise is the analog "external" input** (the 3.5 mm line/mic ADC, nothing plugged in). `OBSERVED`
- With external muted, the output is **exact digital zero**, although "game" (0x47/48 = 0x00, full) was open. In steps 2/3 inputs 3 and 4 were opened at full level and added nothing either. **Every digital input of the GL730 receives zeros.** `OBSERVED`
- So the HDMI audio does not reach the GL730 as non-zero samples. The receiver decodes it (sample packets detected, unmuted, N/CTS valid) and the I2S bus is clocked (the ADV7511 measures CTS 148,501). The samples on the GL730 inputs are zero. The break is between the ADV7604's audio output and the GL730's digital input. `INFERRED`, strong
- Side note: INF `ENABLE_AUDIO_CAP` = 0 only skips creating a separate audio-capture filter factory (`0x11724`). It does not touch hardware. `OBSERVED`

Remaining suspects for the break (none confirmed):
1. The **VX8897** sits in the audio path (A/V delay for frame-rate conversion) and passes zeros until its `SetParam` tables are loaded. We only send `SetAllOutputMode`.
2. An ADV7604 audio-output setting we do not match (which AP pin carries I2S data, MCLK ratio; AFE 0xB5 = 0x00 = 128 fs, which matches the ADV7511's 0x0A ratio set by the driver).
3. The GL730 game-input interface format (regs 0x0E–0x12) does not match the ADV7604's 24-bit I2S.

## Suspect 1 (VX8897 in the audio path): ruled out (static, 2026-11-20)
- The VX8897 mode is chosen in `0x154f0` from dev `+0x540` (`SCALER_OP_MODE`, INF = 2, "user control"). In mode 2 with `+0x548` = 0 (user scaler off; INF `UserEnableScaler` = 0), the driver only calls `SetMode(1)` = `HWReset` + `SetAllOutputMode(1)` (0x8A bit 1, 0x0D bit 7) and **never `SetParam`**. The 12 `REG_..._To_...` tables are frame-rate-conversion presets for scaler modes. `HardwareInit` is empty. `OBSERVED`
- That is exactly what batch V2 does. So on Windows the VX8897 is in the same state as on our card, and it cannot explain the silent audio. `INFERRED`, strong

## Address 0x30 reconsidered: VX8897 or TI AIC3101?
- `TI3101Init` (`0x40d58`) is called **only** from five handlers that first check a magic value 0x57414E47 and run an AT88 routine (`0x194d0`, `0x19630`, `0x197c8`, …). Before calling it they pulse **PCA9539A P0 pin 5** (1 → 0 → 1); this is why pin 5 was once labelled "AT88-related". It is not in the normal bring-up. `OBSERVED`
- The codec's bus is 1 unless DevConfig byte 0x12 = 0. The flash fallback only replaces a blank byte **0x13** (with 3); a blank 0x12 stays 0xFF → bus 1. R8 found nothing on bus 1. `OBSERVED`
- A TLV320AIC3101's 7-bit address is 0x18, the same 8-bit 0x30 where "VX8897" answers on bus 0. If DevConfig 0x12 = 0 on this board, the codec would be **on bus 0 at 0x30**. In that case the chip we have been calling VX8897 might be the codec, or the two share the address through some arrangement we do not know. Our only evidence about 0x30 is 0x8A and 0x0D read back after V2. `GUESSED`
- A cheap read-only test separates the two. A TLV320AIC3101 resets to known page-0 values (public TI datasheet), and the VX8897's registers are unknown. Reading 0x30 page 0 (0x00–0x6D) and comparing would settle it.

## R11 (proposed): read-only identity check of the chip at 0x30 (bus 0)
- Packets: `02 18 01 01 RR`, RR = 0x00–0x6D (TLV320AIC3101 page-0 range). P6/P7 already allow 0x8A and 0x0D.
- No writes. Reads have no side effects on an AIC3101. For an unknown VX8897 that is assumed, as for every other chip so far.
- Fingerprint to compare (TLV320AIC3101 page-0 reset values, recalled from TI's public datasheet, **to be checked against the datasheet before any conclusion**): reg 3 (PLL A) = 0x10, reg 4 (PLL B) = 0x04, reg 0x0B = 0x01, regs 0x0F/0x10 (ADC PGA) = 0x80 (muted), regs 0x11/0x12 = 0xFF (MIC3 not routed), 0x13–0x18 line-input routing ≈ 0x78, DAC volumes 0x2B/0x2C = 0x80 (muted). The driver's own `TI3101Init` writes 0x15 = 0x78 and 0x18 = 0x78, which fits this map.
- Outcome A: the values match → the chip at 0x30 is (also) the codec, never initialised by us; its start-up becomes the next proposal. Outcome B: they do not → the VX8897 owns 0x30, and the codec lead closes.

## R11 result (approved by the user 2026-11-20, `captures/transcripts/2026-11-20-134457-r11-chip30.txt`)
Chip at 0x30, bus 0, regs 0x00–0x6D (`OBSERVED`):
```
00: 00 00 00 10 04 00 00 00 00 00 02 01 00 c0 30 80
10: 80 ff ff 78 78 78 78 78 78 06 00 fe 00 00 fe 00
20: 00 00 00 00 11 00 00 00 00 00 00 80 80 00 00 00
30: 00 00 00 04 00 00 00 00 00 00 04 00 00 00 00 00
40: 00 04 00 00 00 00 00 00 04 00 00 00 00 00 00 00
60: 0c 04 00 00 00 00 02 00 00 00 00 00 00 00        (0x50-0x5F all 00)
```
Compared with the TLV320AIC3101 page-0 reset values (TI SLAS520E; HTML datasheet via a fetch agent, table partly model-extracted):
- **Exact matches on every distinctive register:** 3 = 0x10, 4 = 0x04, 11 = 0x01, 15/16 = 0x80, 17/18 = 0xFF, 19–24 = 0x78, 27/30 = 0xFE, 43/44 = 0x80, 102 = 0x02.
- Differences: output-level registers 51/58/65/72 read 0x04 (datasheet 0x06), 79/86/93 read 0x00 (0x02). Both are bit 1, a read-only status bit in these registers. Also 36 (ADC flags), 96/97 (interrupt flags): status. 10 = 0x02, 14 = 0x30, 25 = 0x06 are unexplained (possibly status or extraction errors). 13 = 0xC0: bit 7 is our V2 write.
- **Conclusion: the chip at 0x30 on bus 0 is a TI TLV320AIC3101, at power-on defaults (PLL off, ADC and DAC powered down).** `INFERRED`, strong. The "VX8897 at 0x30" label was wrong: either the board has no VX8897, or it is not at that address. V2's two writes (0x8A, 0x0D bit 7 = headset-detect enable) went to the codec. They are harmless, and the codec's reset clears them.

## Driver's codec start-up for the Ripsaw (emulated `TI3101Init` `0x40d58` with USB PID 0x0D00, bus 0; `out/emu_ti3101.txt`)
```
PCA9539A P0 pin 5: 1, 10 ms, 0, 10 ms, 1, 10 ms           codec reset pulse
0x03 = 0x91   PLL enable, Q/P            0x0B = 0x01   PLL R = 1
0x04 = 0x10   PLL J = 4                  0x08 = 0xC0   BCLK + WCLK outputs: codec is I2S master
0x05 = 0x00, 0x06 = 0x00   PLL D = 0     0x09 = 0x30   I2S, 32-bit words
0x0C = 0x00   digital filter off         0x15 = 0x78, 0x18 = 0x78   MIC1 paths disconnected
0x0F = 0x0D, 0x10 = 0x0D   ADC PGA +6.5 dB, unmuted
0x16 = 0x1C, 0x13 = 0x1C   LINE1R → right ADC, LINE1L → left ADC, 0 dB, ADC powered
0x0F = 0x0D, 0x10 = 0x0D   (repeated by the driver)
```
Bit meanings come from the datasheet summary. The values are the driver's, from the branch for this exact USB product ID. `OBSERVED` (code) / `INFERRED` (meaning).
Reading: the codec is the **line-in ADC** ("external" input of the GL730) and the **master of that I2S port's bit and word clocks**. Its DAC (headphone output) is left powered down. Whether its clocks also pace the GL730's other ports (and so the HDMI "game" path) is not known. `GUESSED`

## C1 (proposed): the driver's Ripsaw codec start-up, exact
```
01 74 01 02 52   PCA9539A output P0 := 0x52 (pin 5 low; other pins unchanged from 0x72)
(10 ms)
01 74 01 02 72   pin 5 high again
(10 ms)
01 18 01 03 91 | 01 18 01 04 10 | 01 18 01 05 00 | 01 18 01 06 00 | 01 18 01 0b 01
01 18 01 08 c0 | 01 18 01 09 30 | 01 18 01 0c 00 | 01 18 01 15 78 | 01 18 01 18 78
01 18 01 0f 0d | 01 18 01 16 1c | 01 18 01 10 0d | 01 18 01 13 1c | 01 18 01 0f 0d | 01 18 01 10 0d
```
Guard: PCA output P0 = 0x72, codec reg 3 = 0x10 (still at defaults). Undo: the reset pulse alone returns the codec to defaults.
Test: capture with music. The external (line-in) path may now show the codec's ADC idle noise instead of today's noise. The decisive check is whether the HDMI music appears in the capture or in the Lenovo's headphones.

## C1 result (approved by the user 2026-11-20, sent; `captures/transcripts/2026-11-20-135005-*.txt`)
- Guard passed (P0 = 0x72, codec reg 3 = 0x10). Reset pulse + 16 writes acknowledged, 0 refused. P0 back at 0x72.
- Codec read-back: 3 = 0x91, 4 = 0x10, 8 = 0xC0, 9 = 0x30, 0x0F/0x10 = 0x0D, 0x13/0x16 = 0x1C, 0x15/0x18 = 0x78. Exactly as written. 0x0B = 0xC1 (overflow flags), 0x24 = 0xCC (ADC flags changed: ADC running). `OBSERVED`
- Capture (4 s, music playing, 239/239 frames): the external path changed from ±3 noise to **constant DC offsets** (L ≈ +128…+150, R ≈ −155…−175, slowly drifting). With the DC removed, about 1.2 LSB of noise remains, **no music**. `OBSERVED`
- Reading: the codec's line-in ADC now feeds the GL730's external input (DC offset of an idle ADC, nothing plugged in). This confirms the codec is the external-input converter. **The HDMI "game" path still carries zeros**, so the codec's clocks do not gate it. `INFERRED`

## Root-cause candidate: PCA9539A P0 pins 0/1 select the audio source, and ours select component
**DevConfig byte 0x13 decoded** (device init `0x11c54`, input select `0x1bb3c`, TI init): bit 0 = TI3101 codec present, bit 1 = VX8897 present (else the FPGA scaler is used), bit 2 = GL730 mixer object created (dev `+0xA0`), bit 3 = ADV7511 TX present. Byte 0x12 == 0x30 → codec on bus 0. `OBSERVED` (code). Our probes fit **bits 0, 2, 3 set, bit 1 clear** (codec, mixer and TX found; no VX8897 at 0x30). `INFERRED`, without reading the flash.

**Audio input pin and the expander:**
- Device init: `VideoInputPin` (registry; the INF line is commented out, so it reads 0 = HDMI) → dev `+0xE4` = 0 and **audio input pin dev `+0xE8` = 3** (4 when the video pin is component). `OBSERVED` (`0x10xxx`, `param_1[0x1d]`)
- ADV7604 constructor (`0x40390`, disassembly at `0x40577–0x405fe`, `tools/ghidra/DumpAsm.java`): pin 0 := 1, pin 1 := 1, then **if `+0xE8` == 3: pin 0 := 1, pin 1 := 0**, else pin 0 := 0, pin 1 := 1. `OBSERVED`
- Crossbar route handler (`0x1bb3c`): audio pin 3 → the same (1, 0); audio pin 4 → (0, 1) and the GL730 rate set to 48 kHz; and on a board with the codec, a crossbar query that returns non-zero also → (1, 0). `OBSERVED`
- So **pins 0/1 are the audio-source selector: (pin 0, pin 1) = (1, 0) for HDMI, (0, 1) for component.** `INFERRED`, strong
- **Our card is at P0 = 0x72 = (0, 1): component.** W2 (0x32) set pin 0 = 0 because my early emulation left `+0xE8` at 0, so it took the component branch. The GL730 "game" input then sees the empty component audio path, which is exact zeros, as G4 measured. This also explains why no driver step we copied made a difference. `INFERRED`
- Correction to the spec: pins 0/1 were labelled "mode/mux". They are the HDMI/component **audio** mux. Pins 3/4 ("VX8897 mode/reset") have no VX8897 behind them on this board; their real function is unknown.

## M1 (proposed): select HDMI audio, 1 write
```
01 74 01 02 71   PCA9539A output P0: 0x72 -> 0x71 (pin 0 := 1, pin 1 := 0; pins 4, 5, 6 unchanged)
```
Guard: P0 = 0x72, config P0 = 0x00 (all outputs). Undo: `01 74 01 02 72` (W3/W5, already approved).
Test: capture with music, plus headphones on the Lenovo. If the music appears, the bring-up (W2 / `ripsaw-up.sh`) moves to 0x71 and the guards that expect 0x72 are updated.

## M1 result: HDMI AUDIO CAPTURED (approved by the user 2026-11-20, sent; `captures/transcripts/2026-11-20-135608-*.txt`)
- Guard passed. Write acknowledged, 0 refused. P0 now 0x71. `OBSERVED`
- Capture 4 s with Spotify playing to "Razer Ripsaw", video 239/239: **L rms 624.5 (peak +2209/−2274), R rms 634.1**, level changing every 0.5 s (377 → 929 → 439), **L/R correlation 0.96**, about 771 zero crossings/s. That is music, not noise. Before M1: zeros plus the codec's DC offset. `OBSERVED`
- WAV for listening: `captures/raw/2026-11-20-135608-afterM1.wav` (git-ignored, user's own audio).
- **Root cause confirmed: PCA9539A P0 pins 0/1 are the audio-source mux, and HDMI is (pin 0, pin 1) = (1, 0).** `OBSERVED`
- Format, as captured: 16-bit little-endian, stereo interleaved, 48 kHz, in the `58` side blocks. Peak level about −23 dBFS for this track (the Mac's HDMI output is fixed-level). Mixer volumes are those of G3 (0x00 = full).

## Confirmed by the user (2026-11-20)
The captured WAV is the user's Spotify track, and the music plays in the Lenovo's headphones (pass-through audio via T5). M1, C1 and T5 are now part of the bring-up (`scripts/ripsaw-up.sh`, `rs_tx_enable_hdmi_audio`).

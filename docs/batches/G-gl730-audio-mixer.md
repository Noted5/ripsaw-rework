# Batch G: GL730 audio mixer (proposal)

Status: **proposal, waiting for the user's approval** (G1 now; G2 after G1's reads).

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

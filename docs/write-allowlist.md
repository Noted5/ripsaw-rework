# Write allowlist

Every transfer the host sends to the Ripsaw must match an entry here, byte for byte. The real USB transport enforces this list in code (`src/core/allowlist.c`): a packet that is not listed is refused before it reaches libusb, and the refusal is logged.

The device has **no vendor control requests** (spec §4.1). "Writes" are therefore **bulk OUT packets on EP 0x01**. Some of them only ask the card to *read* a chip register; they are listed anyway because they are still host-to-device traffic.

Standard requests the OS or libusb issue on their own (GET_DESCRIPTOR, GET_STATUS, GET_CONFIGURATION, and the interface open/claim, which sends no USB request on macOS) are allowed without an entry. SET_CONFIGURATION, SET_INTERFACE, CLEAR_FEATURE(ENDPOINT_HALT) and device reset are **not** used.

Each entry cites its evidence. Adding an entry needs a spec reference, and a reason it cannot touch flash, firmware or the security chip.

## Process correction (2026-11-19)
Read entries P2, P3a–f, P4 and P5 were added by me, with evidence, but without asking the user first. The user approved P2's purpose implicitly (the W1/W2 approval relied on it), and decision 004 covers receiver-page reads. **From now on every new entry, reads included, is proposed to the user before it goes into code.** P2, P3a–f (PCA9539A reads) and P4/P5 (FPGA reads 0x05/0x06) were confirmed by the user on 2026-11-19 ("Approve both").

## Permanently excluded (spec §0)
Opcodes 0x05, 0x06, 0x07, 0x08, 0x09 (AT88 security chip), 0x0D, 0x15 (flash write), 0x0E, 0x16 (flash read: only with the user's explicit approval, decision 003), any I²C access to address 0xA0, and any opcode not catalogued in spec §4.4.

## Entries

| ID | Bytes (hex) on EP 0x01 | Reply on EP 0x81 | Meaning | Evidence | Risk | Status |
|---|---|---|---|---|---|---|
| P1 | `02 10 01 01 00` | up to 1024-byte buffer; 1 byte expected | I²C write-then-read on bus 0: device 0x20 (FPGA, wire form 0x10), write 1 byte (register 0x00), read 1 byte = FPGA version | spec §4.4 (opcode 0x02 layout, `0x22ffc`), §4.6 (bus path), §9 (`CLFE3::HardwareInit` reads reg 0x00 first, `0x3c858`); FPGA address 0x20 from constructor `0x11c54` | Read of a version register. Opcode 0x02 never writes a chip register. If the bus or address guess is wrong, the I²C transfer NAKs. | **allowed** (2026-11-19) |
| P2 | `02 20 01 01 FB` | up to 1024-byte buffer; 1 byte expected | I²C write-then-read on bus 0: device 0x40 (ADV7604 IO map, wire form 0x20), register 0xFB, 1 byte | ADV7604 IO-map address 0x40 from the driver's map table (spec §1.1) and its init trace (spec §5.5); Linux `adv7604` checks presence by reading IO 0xFB and expecting 0x68 (the reset default HDMI-map address) | Read of an address-assignment register. Proves the tunnel returns real register values, and identifies the receiver. | **allowed** (2026-11-19) |
| P3a–f | `02 74 01 01 RR`, RR ∈ {00, 01, 02, 03, 06, 07} | 1 byte expected | I²C read on bus 0: PCA9539A GPIO expander (0xE8, wire 0x74): input port 0/1 (00/01), output port 0/1 (02/03), configuration port 0/1 (06/07) | Address 0xE8 from constructor `0x11c54`; `CPCA9539A::HardwareInit` (`0x57d38`) reads exactly 02, 03, 06, 07; 00/01 are the standard input registers (PCA9539A datasheet). Register 04/05 (polarity) not included | Reads of a GPIO expander. No state change on read. | **allowed** (2026-11-19) |

| P4, P5 | `02 10 01 01 05`, `02 10 01 01 06` | 1 byte | FPGA (0x20) reg 0x05 `REG_LFE_SYS_CTL`, reg 0x06 `REG_LFE_VI_CLR_FMT` | The driver reads both before a read-modify-write (`SetWorkMode` `0x3cf04`, `SetVideoInputFormat` `0x3c9dc`; spec §9) | Reads. FPGA registers the driver never reads (0x01, 0x02, 0x08) are not readable this way | **allowed** (2026-11-19) |

| P6, P7 | `02 18 01 01 8A`, `02 18 01 01 0D` | 1 byte | VX8897 (0x30, wire 0x18, bus 0) reg 0x8A and 0x0D | `CVX8897::SetAllOutputMode` (`0x2ff98`) reads both before a read-modify-write; VX8897 active per INF `ENABLE_SCALER` = 1 | Reads | **allowed**, approved by the user 2026-11-19 |

| P8 | `02 10 01 01 08` | 1 byte | FPGA reg 0x08 (test-stream switch), to record its power-on value | `docs/batches/L-live-capture.md` | Read of a register the driver never reads; no state change expected (`INFERRED`) | **allowed**, approved by the user 2026-11-20 |

| P9 | `02 10 01 01 07` | 1 byte | FPGA reg 0x07 (audio input format) | `docs/batches/A-audio.md` | Read of a register the driver never reads; no state change expected (`INFERRED`) | **allowed**, approved by the user 2026-11-20 |

## Read patterns (decision 004)
| ID | Pattern on EP 0x01 | Meaning | Evidence |
|---|---|---|---|
| R1 | `02 20 01 01 RR`, any RR | one-byte read of ADV7604 IO map (0x40) register RR | IO map confirmed on the card (P2 = 0x68); reads change no state (decision 004) |
| R2 | `02 34 01 01 RR`, any RR | one-byte read of ADV7604 HDMI map (0x68, its reset-default address per IO 0xFB) | same |
| R3 | `02 32 01 01 RR`, any RR | one-byte read of ADV7604 repeater/KSV map (0x64) | IO 0xF9 = 0x64 read on the card |
| R4 | `02 36 01 01 RR`, any RR | one-byte read of ADV7604 EDID map (0x6C) | IO 0xFA = 0x6C read on the card |
| R5 | `02 22 01 01 RR`, any RR | one-byte read of ADV7604 CP map (0x44) | IO 0xFD = 0x44 read on the card |
| R6 | `02 26 01 01 RR`, any RR | one-byte read of ADV7604 AFE map (0x4C) | IO 0xF8 = 0x4C read on the card |
| R7 | `02 4A 01 01 RR`, RR in 0x00–0x7F except 0x04 and 0x62–0x7D | one-byte read of the GL730 audio mixer (0x94) | exactly the set the driver reads back (`0x3bc68`); approved by the user 2026-11-20 |

## Approved writes (in code)

| ID | Bytes (hex) on EP 0x01 | Meaning | Evidence | Result on the card |
|---|---|---|---|---|
| W1 | `01 74 01 02 33` | PCA9539A output port 0 := 0x33 (pin 1 → 1) | ADV7604 constructor `0x40390`: pins 0 and 1 are driven according to a device mode field (`dev+0xE8`); for mode ≠ 3 the final state is pin 0 = 0, pin 1 = 1 | Approved by the user 2026-11-19. Sent once, guarded (read config 0x00 and output 0x31 first). Accepted. |
| W2 | `01 74 01 02 32` | PCA9539A output port 0 := 0x32 (pin 0 → 0) | same | Sent once. Readback 0x32, input port 0 = 0x32. The ADV7604 still does not answer, so these pins are not its reset. Correction: they are a mode/mux selection, not a reset. |
| W3 / W5 | `01 74 01 02 72` | PCA9539A output port 0 := 0x72 (pin 6 → 1) | `CRXADV7604::TVAPP_MainReset` (`0x41160`, log text "Reset ADV7604"): pin 6 pulse 1 → 0 → 1, 10 ms steps | Approved by the user 2026-11-19. Sent once as W3, W4 (= W2 bytes), W5 with ~12 ms steps, guarded (config 0x00, output 0x32 first). Readback 0x72. 50 ms later the ADV7604 answered IO 0xFB = **0x68**. |
| W4 | `01 74 01 02 32` | pin 6 → 0 | same bytes as W2 | as above |

## Approved batches (in code)

| Batch | Entries | Rule | Result on the card |
|---|---|---|---|
| V: board configuration (`docs/batches/V-board-config.md`) | V1-a `01 74 01 03 4F`, V1-b `01 74 01 07 09`, V2-a `01 74 01 02 62` (V2-b = W3/W5 bytes), V2-c `01 18 01 8A 02`, V2-d `01 18 01 0D 80` | `boardcfg --send` (guard: output P1 0xCF, config P1 0x89); `vxmode --send` (guard: output P0 0x72, config P0 0x00, VX8897 0x8A/0x0D = 0x00; re-checked after the reset pulse) | Approved by the user 2026-11-19. |
| G1: GL730 reset release (`docs/batches/G-gl730-audio-mixer.md`) | **G1** `01 74 01 03 CF`, with V1-a `01 74 01 03 4F`: pulse CF, 5 ms, 4F, 5 ms, CF | `ripsawctl glreset --send` (guard: output P1 0x4F, config P1 0x09) | Approved by the user 2026-11-20. |
| G2: GL730 configuration (`docs/batches/G-gl730-audio-mixer.md`) | **G2**: `01 4A 01 RR VV` where (RR, VV) is in `RS_BATCH_G2` (`src/core/batch_g.c`, 117 entries) | `ripsawctl glinit --send` (guard: output P1 0xCF, GL730 answers) | Approved by the user 2026-11-20. |
| G3: GL730 volumes to 0x00 (`docs/batches/G-gl730-audio-mixer.md`) | **G3**: `01 4A 01 RR 00` for RR in 47 48 45 46 4F 50 4D 4E (`RS_BATCH_G3`) | `ripsawctl glvol --send` (guard: output P1 0xCF, GL730 answers) | Approved by the user 2026-11-20. |
| G4: GL730 gain-matrix diagnostic | **G4-1..6**: `01 4A 01 45 3F`, `46 3F`, `49 00`, `4A 00`, `4B 00`, `4C 00` (restores are G2/G3 pairs) | `ripsawctl glset REG VAL --send` | Approved by the user 2026-11-20 (diagnostic, done and restored). |
| R11: chip at 0x30 (TI AIC3101) reads | **R11**: `02 18 01 01 RR`, RR = 0x00–0x6D (read-only) | `ripsawctl i2cdump 30 RR N` | Approved by the user 2026-11-20. |
| C1: TI AIC3101 codec start-up | **C1-RST** `01 74 01 02 52` (+ W3/W5 `…72`), **C1-xx**: `01 18 01 RR VV` for the 14 driver pairs | `ripsawctl codecinit --send` (guard: P0 0x72, codec reg 3 0x10) | Approved by the user 2026-11-20. |
| M1: HDMI audio source | **M1**: `01 74 01 02 71` (PCA9539A P0 := 0x71) | `ripsawctl audiomux --send` (guard: P0 0x72, config 0x00) | Approved by the user 2026-11-20. **Fixed the silent audio.** |
| R8: suspected TI AIC3101 codec reads (bus 1) | **R8**: `04 18 01 01 RR`, RR = 0x00–0x6D (read-only) | `ripsawctl i2cdump1 30 RR N` | Approved by the user 2026-11-20. |
| R9: ADV7511 HDMI transmitter main-map reads | **R9**: `02 3D 01 01 RR`, RR = 0x00–0xFF (read-only) | `ripsawctl i2cdump 7a RR N` | Approved by the user 2026-11-20. |
| T1: ADV7511 power-up (`docs/batches/T-hdmi-transmitter.md`) | **T1**: `01 3D 01 RR VV` where (RR, VV) is in `RS_BATCH_T1` (`src/core/batch_t.c`, 107 entries since T4) | `ripsawctl txinit --send` (guard: ID 75 11, 0x41 bit 6 set) | Approved by the user 2026-11-20. |
| T2: ADV7511 unmute | **T2**: `01 3D 01 D5 00` | `ripsawctl txunmute --send` (guard: ID 75 11, powered, 0xD5 = 0x01) | Approved by the user 2026-11-20. |
| T3: ADV7511 input format | **T3-a/b/c**: `01 3D 01 15 21`, `01 3D 01 16 30`, `01 3D 01 48 00` | `ripsawctl txformat --send` (guard: ID 75 11, powered, 0x15 = 0x20) | Approved by the user 2026-11-20. |
| T4: ADV7511 CSC red-offset latch | **T4**: `01 3D 01 1E 1A` then `01 3D 01 1F 84` (both now T1 pairs) | `ripsawctl txcsc --send` (guard: powered, 0x1E = 0x1C) | Approved by the user 2026-11-20. |
| T5: ADV7511 HDMI mode + audio | **T5-a..f**: `01 3D 01 AF 06`, `0B 8E`, `0C C4`, `44 09`, `44 49`, `44 69` | `ripsawctl txaudio --send` (guard: powered, HPD+MSEN, AF 04, 0B 0E, 0C C0, 44 01) | Approved by the user 2026-11-20. |
| V1: capture and pass-through volume (`docs/batches/V1-volume.md`) | **V1**: `01 4A 01 RR VV`, RR in 45 46 4D 4E, VV 0x00–0x3F (CS42L73 attenuation, 0x3F mute). Writes of 0x00 to those registers match G3 first and are logged as G3 | `ripsawctl volume CAP% PT% --send`; OBS sliders via `rs_session_set_volume` | Approved by the user 2026-11-21. |
| V2: console (HDMI) volume (`docs/batches/V2-hdmi-volume.md`) | **V2**: `01 4A 01 RR VV`, RR in 47 48 4F 50, VV 0x00–0x3F (CS42L73 "game" input attenuation, 0x3F mute). Writes of 0x00 match G3 first and are logged as G3 | `ripsawctl volume CAP% PT% --send` (V1 registers now via `auxvolume`); OBS "Console volume" sliders | Approved by the user 2026-11-22. |
| X1: Aux → codec LINE2 mix test (`docs/batches/X1-aux-mix-test.md`) | **Withdrawn 2026-11-22, no longer allowed**: `01 18 01 11 0F/FF`, `01 18 01 12 F0/FF` | None (the `ripsawctl x1` command and `scripts/x1-aux-test.sh` were removed) | Approved by the user 2026-11-21 and never sent. Withdrawn after V2 showed the premise was wrong (code review item 14). |
| L3: LED brightness (`docs/batches/L3-led-brightness.md`) | **L3**: `01 10 01 81 VV`, `01 10 01 82 VV`, VV 0x00–0x64 (LED level and ramp target, 0–100 %). Driver values match L2 first | OBS "Card LED brightness" slider via `rs_session_set_led_brightness`; `ripsawctl led PRESET --brightness N --send`, `leddim` | Approved by the user 2026-11-22, after step 1 showed the LED dims at 30/70 %. |
| S1: card picture adjustment (`docs/batches/S1-picture-adjust.md`) | **S1**: `01 22 01 3A VV`, `01 22 01 3B VV`, `01 22 01 3C VV` (any VV); `01 22 01 3E 80` / `01 22 01 3E 00` only | `ripsawctl cpadjust B C S --send`; OBS source sliders via `rs_session_set_picture` | Approved by the user 2026-11-20. |
| R12 + L2: card LED (`docs/batches/L2-led.md`) | **R12**: `02 10 01 01 RR`, RR = 0x80–0x89 (read-only). **L2**: `01 10 01 RR VV` with RR in 0x80–0x89 and (RR, VV) occurring in the driver's PWM init (`87 03`, `89 03`) or one of its 11 LED presets (`src/core/led.c`) | `ripsawctl ledread`, `led PRESET --send`, `ledtour SECONDS --send` (guard: FPGA version read answers) | Approved by the user 2026-11-20. |
| A: FPGA audio input (`docs/batches/A-audio.md`) | **A-FMT** `01 10 01 07 0F` | `ripsawctl audiofmt --send` | Approved by the user 2026-11-20. |
| R: stream restart (`docs/batches/R-restart.md`) | **R-FLUSH** `14` (1 byte); start = F-FMT, F-RES, F-FR, `14`, 100 ms, L-IDLE, 100 ms, F-WORK; stop = L-IDLE, `14` | used by `ripsawctl run` for every start and stop | Approved by the user 2026-11-20. |
| L: live capture (`docs/batches/L-live-capture.md`) | F-FMT, F-RES, F-FR, F-WORK (already approved) + **L-IDLE** `01 10 01 05 00`; no reg 0x08 write | `live --send` after a cold bring-up | Approved by the user 2026-11-20. |
| F: FPGA format and stream (`docs/batches/F-fpga-stream.md`) | F-FMT `01 10 01 06 00`, F-RES `01 10 01 01 0C`, F-FR `01 10 01 02 00`, F-WORK `01 10 01 05 02`, F-START `01 10 01 08 03`, F-STOP `01 10 01 08 01` | Sent by `stream --send` after guard reads (FPGA 64/00/00, receiver locked at 1920 × 1080) | Approved by the user 2026-11-19. Sent once: 6/6 OK, 0 refused. 3.7 MB of correctly framed UYVY stream (colour bars). |
| P: receiver power-up (`docs/batches/P-power-up.md`) | P-BATCH: exactly the 36 approved packets (`RS_BATCH_P_APPROVED` in `src/core/batch_p.c`) | Sent only by `rxpower --send`, after re-reading all 43 registers and finding the dry-run values (`RS_BATCH_P_EXPECTED_INIT`), and after the plan reproduces the approved list exactly | Approved by the user 2026-11-19. Sent once: 36/36 OK, 0 refused. Receiver powered up and TMDS-locked at 1920 × 1080 HDMI within 1 s. |
| C: CEC listen test (`docs/batches/C-cec-listen.md`) | **R13**: `02 40 01 01 RR`, RR = 0x00–0x2F (read-only). **C-PWR** `01 40 01 2A 3F`, **C-RX** `01 40 01 26 01`, **C-RXOFF** `01 40 01 26 00`, **C-OFF** `01 40 01 2A 3E` | `ripsawctl cecread`, `ceclisten SECONDS --send` (guard: the exact C1 power-on values of 0x11, 0x26–0x2A). No logical address or transmit registers. | Approved by the user 2026-11-25 (R13 + C2, then the corrected power values after C1). |
| E: EDID load (`docs/batches/E-edid.md`) | E-SPA `01 32 01 76 9F`; E-EN `01 32 01 77 01`; E-HPD `01 74 01 02 76` (plus `… 72` = W3/W5 bytes for hot-plug low); **E-EDID** `01 36 01 <off> <val>` | E-EDID is accepted only while a SHA-256-verified 256-byte EDID image is registered (`rs_allowlist_set_edid`) and `val` equals the image byte at `off`; the tool registers it for the duration of the batch only. **Pinned images:** the Razer image (`e01e7501…ab6b`) and, since 2026-11-25 (approved by the user), our own "Ripsaw rework" image (`f6237bfc…a0e2`, spec §3.1, decision 021). Both put the HDMI physical address at byte 0x9F, so E-SPA is unchanged. The EDID RAM is volatile: the card shows no EDID without a host (spec §3). | Approved by the user 2026-11-19. Sent once (`captures/transcripts/2026-11-19-225239-edid.txt`): 262 steps OK, 0 refused, readback 256/256 identical, repeater 0x7D = 0x01. macOS then named the display "Razer Ripsaw" (vendor 0x06D8 "AVX", product 0x0013). |

## How a read reply is collected
The driver asks for exactly `rlen` bytes. On macOS we submit a 1024-byte buffer (one full packet) so that an unexpectedly long reply arrives as data, not as a babble/overflow error. The actual length is logged. Timeout: 1000 ms. On timeout or stall the tool stops. It does not retry, clear halt or reset. **Since 2026-11-22 (review item 5, approved by the user):** after a read times out, the next read first empties EP 0x81. It does IN reads of up to 100 ms each, at most 8, until one times out, and discards whatever arrives. That way a late reply can't be taken for the next command's answer. These are IN reads only: no OUT packet is sent, so the allowlist is unchanged. If replies keep arriving 8 times in a row, the read fails with `RS_ERR_STATE` rather than guessing.

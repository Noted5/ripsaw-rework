# Razer Ripsaw (1532:0D00) protocol specification

Living document, written in my own words from analysis of `Ripsawx64.sys` (v3.3007.64.78) and observations on the real card. No Razer code is copied here.

Labels: `OBSERVED` = seen directly (bytes in the file, command output). `INFERRED` = follows from evidence but not yet confirmed on the wire. `GUESSED` = plausible, no direct evidence. A `GUESSED` fact is never implemented as a default.

Addresses are file offsets in `Ripsawx64.sys` unless marked `VA` (image base 0x10000; `.rdata` and `.text` have VA offset = file offset, so VA = 0x10000 + offset).

No Windows USB trace exists (the user has no x64 PC), so wire-level facts are at best `INFERRED` until tested on the card.

## Hardware observations on this Mac (Phase 3)
All `OBSERVED` on the card, serial 201134600209, through the GenesysLogic hub at SuperSpeed. Transcripts in `captures/transcripts/2026-11-19-*`.
- Interface 0 can be claimed by plain userspace libusb: no root, no driver, no system extension.
- **Command channel confirmed:** a command on EP 0x01 gets its reply on EP 0x81. A one-byte register read returns exactly 1 byte.
- **FPGA version = 0x64** (I²C 0x20 reg 0x00, opcode 0x02, bus 0). Stable over 4 reads.
- **PCA9539A at 0xE8 answers on bus 0** (opcode 0x02): input P0 0x31, input P1 0x46, output P0 0x31, output P1 0xCF, config P0 0x00, config P1 0x89. So the I²C tunnel returns real register contents, and the card's own firmware has already configured the expander (config P0 is not the power-on default 0xFF).
- **ADV7604 IO map (0x40) does not answer**: the OUT packet is accepted, and no reply arrives within 1 s. The command channel stays healthy afterwards (no late byte). `INFERRED`: the FX3 sends no reply when the I²C target NAKs.
- **I²C write path confirmed:** `01 74 01 02 33` then `01 74 01 02 32` changed PCA9539A output port 0 from 0x31 to 0x32 (readback and input register both 0x32). Opcode 0x01 layout `01, addr7, sublen=1, reg, value` is correct.
- **Correction:** PCA9539A port 0 pins 0 and 1 are not the ADV7604 reset. The constructor drives them according to a device mode field (`dev+0xE8`): mode ≠ 3 → pin 0 = 0, pin 1 = 1 (a mode or input-mux selection, `INFERRED`). After setting them, the ADV7604 still does not answer.
- **ADV7604 reset = PCA9539A port 0 pin 6**, active low: `CRXADV7604::TVAPP_MainReset` (`0x41160`, log text "Reset ADV7604") pulses it 1 → 0 → 1 with 10 ms steps. On the card it read 0 after power-up (reset asserted).
- **ADV7604 confirmed** (`OBSERVED`, transcript `2026-11-19-224224-rxreset.txt`): after the pulse (output port 0 = 0x72) and 50 ms, IO-map register 0xFB at I²C 0x40 (bus 0) reads **0x68**, the ADV7604 reset value that the Linux driver uses as its presence check. So the Ripsaw's receiver is an ADV7604 at 0x40, and the FX3 answers a NAKed I²C read with no reply at all.

- **EDID load works** (`OBSERVED`, batch E): repeater 0x76 := SPA location, 256 single-byte writes to EDID map 0x6C (`01 36 01 off val`), repeater 0x77 := 0x01, status 0x7D bit 0 set within the poll, then a hot-plug pulse on PCA9539A port 0 pin 2 (1 for 100 ms, back to 0). macOS re-read the EDID and named the display "Razer Ripsaw". This works with the ADV7604 still in power-down (IO 0x0C = 0x60), so the EDID/DDC block does not need the receiver core powered.
- **Receiver lock works** (`OBSERVED`, batch P): after the 36-write power-up (driver order, cross-checked with Linux), the ADV7604 locks to the Mac's 1080p60 within 1 s: IO 0x6A = 0xF1 (TMDS clock and lock on port A), HDMI 0x05 = 0xF0 (HDMI, +H/+V sync), active 1920 × 1080 (HDMI 0x07–0x0A = 57 80 04 38), AVI and Audio InfoFrames present (IO 0x60 = 0x03). The EDID stays active.
- **Stream format confirmed** (`OBSERVED`, batch F): FPGA set to 1920 × 1080 60p UYVY (regs 0x06/0x01/0x02), SYS_CTL 0x05 = 0x02, reg 0x08 = 3. EP 0x83 then delivers 64 KiB transfers that start with `00 FF FF C0` + a header whose checksum is correct, UYVY payload with no 0x00/0xFF bytes, a `00 FF FF C1` trailer with matching id and correct checksum whose bytes `c d` are the height (0x0438 = 1080), then a `00 FF FF 58` block of 3220–3224 bytes (audio-sized for 48 kHz stereo 16-bit at 60 fps). Content: colour bars (see batch F); whether that is an FPGA test pattern or a no-input fallback is open.
- **Stream details** (`OBSERVED`, batch F capture, C parser `ripsaw-parse`): units start at 32 KiB-aligned stream offsets; the gap between a unit's side block and the next C0 is filled with alternating `AA 55`. When data is lost (slow reader), the units shrink by whole 3840-byte lines (419 and 514 lines seen), so the FPGA drops complete lines rather than arbitrary bytes.
- **Second stream attempt gave no data** (`OBSERVED`, 2026-11-19 23:19, overlapped reader, 16 × 64 KiB in flight): all transfers timed out. It came after the first run had stalled and with FPGA SYS_CTL already 0x02. `INFERRED`: the stream path stays wedged after the first overflow until a reset or re-init; an unplug/replug will tell.
- **Receiver output while the bars were captured** (`OBSERVED`, reads): CP 0xFF = 0x08 (not in free run), CP 0xB1 = 0x8D (STDI locked), IO 0x6A = 0xF1 (TMDS locked), IO 0x03 = 0x80 (OP_MODE_SEL 4 = SDR 4:2:2 2×, 8-bit: a 16-bit 4:2:2 bus), IO 0x04 = 0x42. So the receiver is locked and outputting.
- **FPGA reg 0x08 is written only at stream start (3) and stop (1)** in the whole driver, so under Windows it stays 3 while live video is shown. The bars are therefore most likely the FPGA's no-input output, not a pattern selected by reg 0x08 (`INFERRED`).
- **INF configuration** (`Ripsawx64.inf`, `OBSERVED`): `BoardIndex` = 1, `ENABLE_SCALER` = 1, `SCALER_OP_MODE` = 2, `GPIO_RESET_FPGA` = 0, `GpioI2CEnable` = 0 (the later line wins), `DecoderGpioI2c` = 0, `DelayPowerDownSec` = 20, `DeviceSupportedMode` = 2, `DrvProcType` = 3. **Correction to §5.2:** the Ripsaw runs the BoardIndex-1 branch of the hardware init: PCA9539A `HardwareInit`, then **port 1 pin 7 made an output and driven low** (registers 3 and 7, bit 7), then `0x12c64` (colour settings, receiver reset pulse, receiver `HardwareInit`, colour adjustments). On the card, port 1 pin 7 is currently an input (config P1 = 0x89).
- **VX8897 is active on the Ripsaw** (`OBSERVED` in code + INF): with `ENABLE_SCALER` = 1 its register writes are not skipped. Control: PCA9539A port 0 **pin 4 = VX8897 reset** (`HWReset`: 1, 0, 1 with waits), **pin 3 = mode line** (mode 1 → 0, mode 2 / power-down → 1). `SetMode(1|2)` runs `HWReset`, then **`CVX8897::SetAllOutputMode`**: VX8897 (I²C 0x30, bus 0) reg 0x8A bit 1 and reg 0x0D bit 7 set (mode 1) or cleared (mode 2). The mode comes from `SCALER_OP_MODE` (dev `+0x540`). `INFERRED`: these enable the VX8897's outputs; it may sit between the receiver and the FPGA and/or feed the HDMI pass-through, which would explain both the colour bars and the dark pass-through. None of this has been sent.
- **Full-rate streaming works** (`OBSERVED`, cold run 2026-11-19 23:34): with 16 × 64 KiB transfers in flight, EP 0x83 delivers 1080p60 UYVY at ≈ 248 MB/s through the hub with no timeouts. Units are complete frames of exactly 4,147,200 bytes with consecutive IDs and valid trailers. Header `flags` = 0x81 on every complete frame (0x00 on the first, partial one). The content is a static 8-bar colour pattern generated by the FPGA, not the receiver's video (see batch V result). What switches the FPGA from its pattern to live input is still unknown.
- **LIVE CAPTURE WORKS** (`OBSERVED`, 2026-11-20 02:39, batch L): cold bring-up (W1/W2, V1, W3–W5, E, P, V2), then FPGA format (0x06 = 0, 0x01 = 12, 0x02 = 0) and `SetWorkMode` (0x05 = 0x02), with reg 0x08 left at its power-on value 0x01. EP 0x83 then carries the Mac's real 1080p60 picture as UYVY, framed exactly as in §7.
- **GL730 audio mixer** (`OBSERVED` in code, emulated init): I²C 0x94 bus 0, reset = PCA9539A port 1 pin 7 (active low), registry `...\GL730` volumes for "PC" (capture) and "TX" (pass-through) paths, init = reset pulse + 90-entry table + ~20 writes + 6 bit fields (`docs/batches/G-gl730-audio-mixer.md`). Our V1 holds it in reset. `INFERRED`: HDMI audio passes through it to the FPGA and to the pass-through output.
- **FPGA reg 0x07 written** (batch A, 2026-11-20 03:35): read 0x00 before, 0x0F after. Side blocks still empty.
- **Receiver audio is working** (`OBSERVED`, reads 2026-11-20): audio PLL locked, sample packets detected, not muted, CTS 148,500 / N 6,144 (48 kHz), I2S 24-bit output, audio pins enabled. The FPGA's audio input (reg 0x07) is the missing piece: the driver writes 0x0F for the Ripsaw (INF `AUDIO_ENDIAN` = 0; `CLFE3::SetAudioInputFormat` writes only the endianness: 0x00 big-endian, 0x0F otherwise). Proposal: `docs/batches/A-audio.md`.
- **Audio not yet captured** (`OBSERVED`, 2026-11-20 02:42, Mac audio output set to the "Razer Ripsaw" display, receiver reports an Audio InfoFrame, IO 0x60 = 0x03): in live mode every `58` side block has length 0. In test mode the FPGA filled them with synthetic data (`c0 0a c1 0a …`, 3220 bytes). `INFERRED`: the FPGA's audio input is not configured yet. The driver sets it with `CLFE3::SetAudioInputFormat` (FPGA reg 0x07: sample size, rate, channels) and configures the receiver's audio output (`ADIAPI_TvSetAudioInterface`) and the TI3101 codec. Not traced yet.
- **Restart offset** (`OBSERVED`, 2026-11-20): frames are complete after a cold bring-up, but after stop (L-IDLE) and restart (F-WORK) every frame is exactly 32,768 bytes short, and that block appears after the trailer (the "stray block" below). Reads-only draining does not fix it. The driver detects this case (frames short by a multiple of 16 KiB) and recovers with `SetIdleMode` + **opcode 0x14** + VX8897 `SetMode(1)` + format + work mode (`0x147e8`, `0x14608`), or in `0x1f8e0` with 0x14 → 100 ms → idle → 100 ms → work mode. `INFERRED`: opcode 0x14 = FX3 stream/DMA reset. Proposal: `docs/batches/R-restart.md`.
- **Continuous streaming is solid** (`OBSERVED`, `ripsawctl run`, 16 × 64 KiB in flight on a user-interactive I/O thread): 10 s at 249.7 MB/s, 38,457 transfers, 0 timeouts, 0 errors, about 60 units/s, through the hub.
- **Stray 32 KiB video blocks between units** (`OBSERVED`, live mode): after the (empty) side block of each frame, the `AA 55` filler contains one 32 KiB block of UYVY-like pixel data starting on a 32 KiB stream boundary, outside any C0/C1 pair. The parser discards it; frames remain exactly 4,147,200 bytes. Meaning unknown (possibly a flushed FPGA buffer). Watch for it in long runs.
- **macOS side note:** with the Mac's audio output set to an HDMI display, macOS removes its volume control (fixed-level digital output). Expected behaviour, not caused by the card.
- **HDMI pass-through still dark after live capture** (`OBSERVED` by the user, 2026-11-20). Capture does not depend on it. Candidate: the VX8897 needs more than `SetAllOutputMode` (its `SetParam` tables), or another enable not yet found.
- **Colour bars = the USB port-checker test stream** (`OBSERVED` by elimination, confirmed by batch L; `docs/batches/L-live-capture.md`): FPGA reg 0x08 is written only by `0x23838`, which only a timed KS property handler (`0x1efe0`, default 60 s auto-stop) starts with "1". The real KS capture path never writes reg 0x08. Read-only check: with reg 0x08 = 1 the stream stops (leftover 75 % cyan bar data only).
- **SELECT_INTERFACE at capture start is a no-op on this card** (`OBSERVED` in code): `0x1d8ac(0, 1)` first checks for alternate setting 1, which this card does not have, and then sends nothing.
- **Complete list of FPGA registers the driver writes** (`OBSERVED`, every call of `CLFE3::WriteRegister`): 0x01, 0x02, 0x06 (video input format), 0x05 (SYS_CTL bit 1 set in `SetWorkMode`, cleared in `0x3cfb4`), 0x08 (3 at stream start, 1 at stop), **0x07** (`CLFE3::SetAudioInputFormat`: sample size, rate 32/44.1/48/96/192 kHz, 2/4/… channels), **0x22** (`CLFE3::setEnableFPGAScaler`), and 0x80–0x89 (LED/PWM patterns from `0x1f164` and `0x3d0c8`/`0x3d15c`/`0x3d274`/`0x3d33c`). No other FPGA register is ever written, so there is no separate "live input" switch on the FPGA side that we have missed.
- **HDMI pass-through still dark after batch V** (`OBSERVED` by the user, cold run 2026-11-19 23:34). Together with the FPGA showing its own pattern, this points upstream: the receiver is locked on the HDMI side but probably does not drive usable video onto its output bus yet. The driver's signal-present configuration of the receiver (§5.6) is the leading suspect.
- **VX8897 present** (`OBSERVED`): answers at 0x30 on bus 0; after `SetAllOutputMode(1)` reg 0x8A = 0x02, reg 0x0D = 0xC0.
- **HDMI pass-through output is dark** (`OBSERVED` by the user: Mac → Ripsaw HDMI IN, Ripsaw HDMI OUT → Lenovo 1080p60 monitor, monitor shows nothing). Its path is not set up by batches E/P/F. Candidates: the VX8897 (I²C 0x30) or the FPGA.
- **Hot-plug: PCA9539A port 0 pin 2, active low via an inverter** (`OBSERVED`): 0 = connected (normal), 1 = unplugged.

## 0. Never-send list
These code paths exist in the driver. Nothing reached from them may ever be sent to the card, whatever the analysis shows:
| Driver code | Why |
|---|---|
| `CryptoAT88::*` (`CryptoFuse`, `ClearSecurityEEPROM`, `ClearConfigMemory`, `SetCryptoSerialNumber`, `CustomizeHWInit`, `CryptoSetCS`) | Atmel AT88 CryptoMemory. Fuse blowing is irreversible; clearing it may make the card refuse to work. Read-only use (`CryptoCheck`, `GetCryptoSerialNumber`) is also excluded until its requests are fully understood, because AT88 authentication changes the chip's state. |
| `Device::getHwInfoFromFX3Flash` and anything that writes FX3 SPI flash ("Change DevConfig value") | FX3 firmware and card configuration live there. A bad write bricks the USB side. |
| Any FPGA configuration or flash programming path | The FPGA bitstream is in onboard flash (`INFERRED`, §2). |
| Opcodes **0x05, 0x06, 0x07, 0x08, 0x09** | The AT88 CryptoMemory wire protocol (§4.6). |
| Opcodes **0x0D, 0x15** (24-bit-address write and its companion) | FX3 flash write path. |
| Opcode **0x0E, 0x16** (flash read and status) | Read-only, but flash traffic. Only with the user's explicit approval. |
| Opcode 0x01/0x03 to I²C address **0xA0** | 2-byte-addressed EEPROM, likely the FX3 boot/config EEPROM. |

## 1. Hardware model
| Part | Evidence | Label |
|---|---|---|
| USB bridge: Cypress EZ-USB FX3, boots from its own SPI flash | String `getHwInfoFromFX3Flash`; enumerates as 1532:0D00 (not the 04B4:00F3 bootloader) before any host driver runs | `INFERRED` |
| FPGA: Lattice ECP3 (class `CLFE3`, "LFE3" is the ECP3 part prefix), register access via `ReadRegister` / `WriteRegister`, an optional FPGA scaler, work modes, idle mode, internal test pattern (`SetInterPattern`) | strings | `INFERRED` |
| HDMI receiver: ITE IT6603 (class `CVampVDecoderIT6603`: HDCP, AVI/Audio InfoFrames, 5 V detect, SCDT sync detect) | strings | `INFERRED` |
| Analog/HDMI front end: ADI ADV7604 (class `CRXADV7604`, ADI's reference "ADIAPI" software stack) | strings | `INFERRED` |
| GPIO expander: NXP PCA9539A (class `CPCA9539A`), used to reset/power the receivers | strings | `INFERRED` |
| `CVX8897`: unknown part with register tables named like `REG_1280_720_60P_422_To_1280_720_30P_422` (frame-rate conversion) | strings | `INFERRED` role, part `GUESSED` |
| Security chip: Atmel AT88 CryptoMemory | strings | `INFERRED` |
| Both IT6603 and ADV7604 code exist in one driver. For PID 0x0D00 the driver has a dedicated branch that programs the ADV7604 (`0x22518`), and the ADV7604 init writes the Ripsaw EDID. So the Ripsaw's HDMI receiver is the **ADV7604** | `0x22518`, `0x48910` | `INFERRED` |
| TI TLV320AIC3101 audio codec, reset through the PCA9539A (`CRXADV7604::TI3101Init`, "This SKU does not support TI3101") | strings, `0x40d58` | `INFERRED` |

### 1.1 I²C addresses (8-bit form; the wire carries `addr >> 1`)
| Chip | Address | Evidence |
|---|---|---|
| Lattice ECP3 FPGA (`CLFE3`) | **0x20** | constructor at `0x11c54` stores 0x20 |
| PCA9539A GPIO expander | **0xE8** | constructor stores 0xE8 |
| VX8897 | **0x30** | constructor stores 0x30 |
| ADV7604 maps (table at VA `0x80b60`) | `40 22 4C 70 94 44 48 52 60 62 64 68 6C 78 7C 80 90 84 54 A0 5C A8 70 7E` | index 0 = 0x40 matches the ADV7604 default IO-map address; index 12 = **0x6C is the EDID map** (the 256 EDID bytes are written there); index 10 = 0x64 holds the register-0x77 EDID control bit |
| 2-byte-addressed EEPROM | **0xA0** | special case in opcode 0x01. Never written |
These are `OBSERVED` as constants; whether the board wires each chip is `INFERRED`.

Host access to the I²C chips is tunnelled through the card (`I2CSubSend` / `I2CSubRecv`, `HAL_I2CReadByte` / `HAL_I2CWriteBlock`). Transport (control vs bulk EP 0x01) is not yet known.

## 2. Firmware and bitstream (Unknown 3)
- `OBSERVED`: the `.sys` has no high-entropy blob except its Authenticode signature (security directory, file 0xa6580–0xaaa50). No PE resource payload (`.rsrc` is 0x408 bytes).
- `OBSERVED`: no Xilinx sync word (`AA 99 55 66`), no Lattice preamble (`FF FF BD B3`), no FX3 image header in the file.
- `INFERRED`: the host does **not** upload FX3 firmware or an FPGA bitstream. Both load from onboard flash at power-up. To be confirmed in Ghidra by checking that no routine streams a large static buffer to the device.

## 3. EDID (Unknown 6, part)
- `OBSERVED`: a 256-byte EDID (base block + one CEA-861 extension, both checksums valid) at file offsets **0x56e00** and **0x63900** (identical bytes, SHA-256 prefix `e01e7501a633651b`). Manufacturer `AVX`, product 0x0013, EDID 1.3, monitor name "Razer Ripsaw", range limits V 24–61 Hz, H 15–68 kHz, max pixel clock 170 MHz. DTDs: 1280×720 (74.25 MHz) and 1920×1080 (148.5 MHz). CEA VICs: 16 (1080p60, first), 31 (1080p50), 5, 20 (1080i), 4, 19 (720p), 2, 17 (480p/576p), 6, 21 (480i/576i), 32, 34, 33 (1080p24/30/25), 1 (VGA).
- `OBSERVED`: two ADI reference EDIDs ("ADI HDMI TV", manufacturers `ATV` and `ADI`) at 0x5e3f0 and 0x5e4f0.
- `OBSERVED` (on this Mac): with an HDMI source attached and no host driver, the card presents **no usable EDID**. macOS reports vendor/model/serial 0 and falls back to CEA defaults (`docs/device-enumeration.md`).
- `INFERRED`: the driver writes the "Razer Ripsaw" EDID into the HDMI receiver's EDID RAM at start-up and on hot-plug (`doHDMIEdidHotPlug`; skipped in "Factory Mode"). How it is written is not yet known.
- Copies of the blobs are in `re/extracted/` (git-ignored, Razer data).

### 3.1 "Ripsaw rework" EDID (our own, decision 021)
Built by `rs_edid_rework_build()` (`src/core/edid.c`) from the public EDID 1.3 and CEA-861 / HDMI 1.4 layouts. No bytes come from the Razer image. SHA-256 `f6237bfcd32601685165eedb2c9b59118ff0387e223ad6e81c4c2d07bc9fa0e2`, pinned in `src/core/edid.h`. `tests/test_edid.c` decodes it back.

What it says, and why:
- **Identity:** maker code `RSW`, which is not in the UEFI PNP registry (checked 2026-11-25, 2,557 entries). Product 0x0001, serial 0, week 48 of 2026, EDID 1.3. Display name "Ripsaw rework" (the name field holds at most 13 characters).
- **Picture limits:** the FPGA has codes only up to 1920 × 1080 at 60 Hz (§ FPGA registers 0x01/0x02, `OBSERVED`), and the receiver passes 8-bit 4:2:2 to it (IO 0x03 = 0x80, `OBSERVED`). So the EDID offers nothing above 1080p60 and no deep colour, HDR, 4:2:0, HDMI Forum block (HDMI 2.x, ALLM, VRR) or interlaced modes. The plugin rejects interlaced input today.
- **Base block:**
  - preferred timing 1080p60 (148.5 MHz), second timing 720p60 (74.25 MHz), both CEA timings with +H/+V sync;
  - range limits V 23–61 Hz, H 15–68 kHz, pixel clock up to 150 MHz;
  - standard timings 1920 × 1080 and 1280 × 720 at 60 Hz; established timing 640 × 480 at 60 Hz;
  - BT.709 primaries with D65 white, gamma 2.2;
  - image size 1600 × 900 mm, screen size 160 × 90 cm.
- **CEA extension:**
  - **Video, 14 entries, progressive only:**

    | Resolution | VICs |
    |---|---|
    | 1080p | 16 (60, native), 31 (50), 34 (30), 33 (25), 32 (24) |
    | 720p | 4 (60), 19 (50), 62 (30), 61 (25) |
    | 480p | 2, 3 |
    | 576p | 17, 18 |
    | VGA | 1 |

    Each maps to an approved FPGA code pair (batch F/F2). 720p30 and 720p25 have not been captured yet.
  - **Audio:** LPCM, 2 channels, 32 / 44.1 / 48 kHz, 16-bit; speakers front left/right. This is what the card handles today.
  - **Colour formats:** YCbCr 4:4:4 and 4:2:2 are flagged as supported, in addition to RGB, which is mandatory. Sending 4:2:2 saves the receiver one conversion.
  - **HDMI VSDB:**
    - physical address 1.0.0.0;
    - no deep colour;
    - maximum TMDS clock 150 MHz;
    - content type "Game" supported (CNC3);
    - no latency fields.
  - **Video capability block:** RGB and YCbCr quantization range selectable (QS = QY = 1). The source then states full or limited range in its AVI InfoFrame. `INFERRED`: the receiver's colour conversion follows the AVI range, so the colour range setting should match more often. To be checked on the card with a console.
  - **Layout constraint:** the HDMI VSDB physical address must stay at EDID byte 0x9F. That is the value of the approved E-SPA write (repeater 0x76 := 0x9F), so batch E sends exactly the same packets apart from the EDID bytes. The 14 video entries are sized for this.
- **How it is loaded:** batch E, unchanged. E-EDID bytes are accepted only while a pinned image is registered: the Razer image or this one.
- **When it is loaded:** batch E runs only while the card's video is down, at the first bring-up after power-on. A different choice therefore applies after the card is replugged. After each bring-up the session reads EDID bytes 8–11, 127 and 255 (R4 reads) and logs which EDID the card holds.

## 4. Transport and command catalogue

Ghidra 12.2 project: `~/Code/ripsaw-build/ghidra/ripsaw` (not in git). Addresses below are Ghidra VAs.

### 4.1 USB layer
| Helper | Purpose | Label |
|---|---|---|
| `0x1ca14` | Synchronous URB submit (IOCTL_INTERNAL_USB_SUBMIT_URB 0x220003), 5 s timeout | `OBSERVED` |
| `0x1cbe0` | Synchronous bulk transfer (URB function 0x09) on (interface, pipe index); IN if the endpoint has bit 7 set; always SHORT_TRANSFER_OK | `OBSERVED` |
| `0x1ddbc` / `0x1dfe4` | Asynchronous bulk transfer; the second always 0x10000 bytes | `OBSERVED` |
| `0x1db7c` | Asynchronous isochronous transfer (function 0x0A). Not usable here: the card has no isochronous endpoints | `OBSERVED` |
| `0x1cd90` | ABORT_PIPE (function 0x02) | `OBSERVED` |
| `0x1cea8`, `0x1d1f8`, `0x1e344` | GET_DESCRIPTOR (function 0x0B): device (18 B), each configuration, strings | `OBSERVED` |
| `0x1d450`, `0x1d8ac` | SELECT_CONFIGURATION / interface via USBD_CreateConfigurationRequestEx | `OBSERVED` |

- **The driver sends no vendor or class control requests at all.** The only URB functions in the binary are 0x02, 0x09, 0x0A, 0x0B and select-configuration. `OBSERVED` (tally of every URB build site in the decompilation). Consequence: every device command travels over **bulk endpoints**, and the "write allowlist" is a list of bulk command packets, not control requests.

### 4.2 Endpoint roles
The pipe choice (`0x22c8c`) depends on the configuration's `bNumInterfaces`. For a one-interface configuration, which is what this card reports, it uses pipe index 0 as command OUT, index 1 as command IN, and index 5 as the stream. Windows numbers pipes in endpoint-descriptor order, so on this card:

| EP | Role | Label |
|---|---|---|
| 0x01 OUT | command packets | `INFERRED` |
| 0x81 IN | command responses | `INFERRED` |
| 0x83 IN | stream (read in 64 KiB transfers) | `INFERRED` |
| 0x02 OUT, 0x82 IN, 0x03 OUT | not used by the one-interface path seen so far | `INFERRED` |

### 4.3 Command transaction (`0x22e7c`)
`send(cmd, cmd_len, resp, resp_len)`, serialised by a mutex:
1. If `cmd_len > 0`: bulk OUT `cmd` on the command pipe.
2. If that succeeds and `resp_len > 0`: bulk IN up to `resp_len` bytes on the response pipe.
3. Byte 0 of `cmd` is an opcode. The function silently drops (returns success, sends nothing) any opcode outside {0x01–0x09, 0x0B–0x10, 0x14–0x16, 0x29, 0x2A}. `OBSERVED`.

### 4.4 Opcodes
Methods of the command object (vtable VA `0xaa0f0`, built in `0x171f0`). Layouts are byte offsets in the OUT packet. Purposes are `INFERRED` unless noted; no wire trace confirms them.

| Op | OUT layout | IN reply | Wrapper | Probable purpose | Allowlist status |
|---|---|---|---|---|---|
| 0x01 | `01, addr7, sublen, sub[sublen], data[n]`; `sublen` = 1, or 2 when addr8 = 0xA0 | none | `0x231e4` | I²C write, bus A (`addr7` = 8-bit address >> 1). Reached via I²C-bus `SubSend` (§4.6) | candidate, per target chip and register. **Address 0xA0 NEVER** (2-byte-addressed EEPROM: likely FX3 boot/config EEPROM) |
| 0x03 | `03, addr7, 1, sub, data[n]` | none | `0x231e4` | I²C write, bus B | candidate, per target chip |
| 0x02 | `02, addr7, wlen, rlen, wdata[wlen]` | `rlen` bytes | `0x22ffc` | I²C write-then-read, bus A (register read) | read-only probe candidate |
| 0x04 | `04, addr7, wlen, rlen, wdata[wlen]` | `rlen` bytes | `0x22ffc` | I²C write-then-read, bus B | read-only probe candidate |
| 0x05 | `05, data[n]`, then the driver waits 8 ms | none | `0x23f08` | **AT88 CryptoMemory**: send 4-byte command | **NEVER** |
| 0x06 | `06, n` | `n` bytes | `0x23fe0` | **AT88**: read n bytes | **NEVER** |
| 0x07 | `07, data[n]`, then 8 ms wait | none | `0x2412c` | **AT88**: write data | **NEVER** |
| 0x08 | `08` | none | `0x23e80` | **AT88** (start/reset of the 2-wire bus) | **NEVER** |
| 0x09 | `09, n` | none | `0x24204` | **AT88**: wait n clocks | **NEVER** |
| 0x0B | `0B, pin, a, value` | none | `0x22d88` | **FX3 GPIO set**. Seen: `0B 2D 01 v`, a reset pulse on pin 0x2D (45) during hardware init | candidate (exact values only, §5) |
| 0x0D | `0D, a2, a1, a0, lenH, lenL, data[len]` | none | `0x2339c` | **24-bit-address memory write: shaped like SPI flash programming** | **NEVER** |
| 0x15 | `15, b` | none | `0x2339c` (alt mode) | companion of 0x0D (shaped like a flash erase/command byte) | **NEVER** |
| 0x0E | `0E, a2, a1, a0, lenH, lenL` | `len` bytes | `0x2354c` | **FX3 flash read**. Seen: `0E 02 07 FE 02 00` (512 bytes) in `getHwInfoFromFX3Flash`; the last 32 bytes are the board's hardware info | **blocked**: read-only, but flash traffic. Needs the user's explicit approval (see §5.3) |
| 0x16 | `16` | 1 byte | `0x2354c` (alt mode) | companion read (shaped like flash status) | **NEVER** |
| 0x0F | `0F, a, b` | none | `0x23708` | unknown, two arguments | blocked (unknown) |
| 0x0F | `0F, n, rec[n×5]` (n < 13), only if a device version field > 0x101 | 1 byte | `0x22dc4` | batched 5-byte records (register batch?). Same opcode as above, other layout | blocked (unknown) |
| 0x10 | `10, a` | none | `0x23708` (alt mode) | unknown | blocked (unknown) |
| 0x14 | `14` | none | `0x23c84` | **FX3 stream reset/flush** (`INFERRED`: used in the driver's restart `0x1f8e0` and recovery `0x147e8` paths) | proposed (batch R) |
| 0x52 'R', 0x53 'S' | `52, b` / `53` | 1 byte | `0x22f88`, `0x22fc8` | never reach the wire (filtered out by `0x22e7c`) | n/a |
| 0x29, 0x2A | ? | ? | not found yet | | blocked |

### 4.6 Path from chip drivers to opcodes
`OBSERVED` call chain: chip object (ADV7604, FPGA, PCA9539A, VX8897, IT6603) → I²C-bus object (vtable VA `0xa9b10`, device field `+0x4a0`) → inner object with a mutex (vtable `0xa9b98`) → command object (device field `+0x268`) → `0x22e7c`.
| Bus method | Inner method | Command slot | Opcode |
|---|---|---|---|
| `+0x08 SubSend(addr8, sub, sublen, data, len, bus)`; sub+data ≤ 60 bytes | `+0x18` | `+0x78` | 0x01 (bus 0) / 0x03 (bus 1) |
| `+0x10 SubRecv(addr8, sub, sublen, buf, len, bus)` | `+0x20` | `+0x70` | 0x02 / 0x04 |
| `+0x30` / `+0x38` / `+0x40` / `+0x48` / `+0x50` | direct | `+0xc0` / `+0xc8` / `+0xd0` / `+0xb8` / `+0xd8` | 0x05 / 0x06 / 0x07 / 0x08 / 0x09: used **only** by the AT88 library (through a global set in the `CryptoAT88` constructor) |
Every chip helper seen so far passes bus 0, so normal traffic uses opcodes 0x01/0x02 (`INFERRED`; the decompiler lost the bus argument at one call).

### 4.5 Stream start/stop (`0x23838`, vtable slot 0xA0)
- Start: calls two methods on the FPGA/front-end object (`0x3d404(obj, 1)`, then `0x3cf04`), clears counters, then `0x23a70`: waits 100 ms and queues **8 bulk IN transfers of 0x10000 bytes** on the stream pipe. Each completion counts non-empty and zero-length transfers and resubmits (`0x23de8`). `OBSERVED`.
- Stop: marks stopping, ABORT_PIPE on the stream pipe, waits up to 5 s for outstanding transfers, waits 100 ms, then `0x3d404(obj, 0)`. `OBSERVED`.
- Open: where the received bytes are parsed. `0x23de8` does not touch the data, so frames are consumed elsewhere (KS pin path, `ParseAVerData`).

## 5. Initialisation order

### 5.1 Driver construction (`0x11c54`) `OBSERVED`
Builds the logger, I²C-bus object, AT88 object, PCA9539A (0xE8), VX8897 (0x30), FPGA (0x20) and reads the hardware-info block (`getHwInfoFromFX3Flash`, opcode 0x0E). Bits in that block decide which optional objects exist (`DevConfig` byte 0x13: bit 2 creates an extra object at device `+0xa0`, bit 3 sets an ADV7604 option; byte 0x12 = 0 clears another option). A blank byte (0xFF) is replaced by **3**.

### 5.2 Hardware init (`0x12fa0`, called from the power state machine `0x13370`) `OBSERVED`
1. AT88 initialisation and anti-clone check. If the registry value `Key` equals 0x153B74E, the check is skipped. If the check fails, the driver tears down all chip objects. **This check happens entirely in the host driver. Our implementation does not perform it** (decision 002). `INFERRED`: the card does not depend on it, because the vendor's own driver has a bypass that skips it entirely.
2. FX3 GPIO reset (BoardIndex 0): opcode 0x0B on pin 0x2D. With the default registry value `GPIO_RESET_FPGA` = 0, this is a single `0B 2D 01 v` with v = 1 if a device flag at `+0xe4` is set, else 0. With `GPIO_RESET_FPGA` = 0x2D: 1, wait 500 ms, 0, wait 500 ms, 1.
3. Receivers power on: IT6603 object (`+0x60`), ADV7604-side object (`+0x68`, two power methods), VX8897 (`+0x70`), when present.
4. If bcdDevice < 0x0203, wait 2 s. (This card: 0x0210, so no wait.)
5. FPGA `HardwareInit` (§9).

### 5.3 Stream power-up (`0x12ba4`) `OBSERVED`
Powers the receiver objects again, sets the ADV7604 operating mode, runs `0x4b900`, and calls the ADV7604 object's `+0x10` power method.

### 5.4 EDID programming (`ADIAPI_TvInit`, `0x48910`) `OBSERVED`
1. Read-modify-write: ADV7604 map[10] (0x64) register 0x77, bit 0 := 1.
2. PCA9539A `SetGPIO(port 0, pin 2, output, 0)`: hot-plug low.
3. Write the 256-byte Ripsaw EDID (§3) to I²C 0x6C, one byte per transaction: register = offset 0–255, value = EDID byte. On the wire, each is `01 36 01 <offset> <byte>`.
4. Hot-plug pulse (`0x153e4`): port 0 pin 2 := 0, wait 10 ms, := 1, wait 100 ms, := 0.
- `INFERRED`: the GPIO line drives the HDMI hot-plug signal (or its inverse). The final level being 0 suggests the line is active-low, or that the pulse only signals a re-read. To be checked on the card: the Mac should re-read the EDID and show "Razer Ripsaw".
- PCA9539A encoding (`0x57fac`) `OBSERVED`: standard registers (2/3 output port 0/1, 6/7 configuration port 0/1; 1 = input). `SetGPIO(port, pin, dir, value)` does read-modify-write on register `6+port` (clear the pin's bit for output), then on register `2+port` (set or clear the bit). So the hot-plug line is **port 0, bit mask 0x04**. On the wire, a register read is `02 74 01 01 <reg>` (1-byte reply) and a write is `01 74 01 <reg> <val>` (0xE8 >> 1 = 0x74).
- `CPCA9539A::HardwareInit` (`0x57d38`) only reads registers 2, 3, 6, 7. A second variant (`0x57e8c`) writes all four from arguments; its callers and values are not traced yet.

### 5.5 ADV7604 bring-up, recovered by emulation
Method: Ghidra's p-code emulator ran the driver's own routines on a fake receiver object, with every I²C helper replaced by a stub that logs the access and returns 0 for reads (`tools/ghidra/EmuAdv.java`). Sequence: constructor `0x40390` → `HardwareInit` `0x40fe8` → `TvSetOperatingMode(1)` `0x49254` → `0x4b900` → one poll pass (interrupt routine `0x46540`, `0x4f30c`). Result: 1,548 ordered operations. The raw trace stays outside the repo (`~/Code/ripsaw-build/ghidra/out/emu_full.txt`, SHA-256 prefix `e39d8460bcb1a9ae`).

Limits: every read returned 0, so the trace is the "no signal, all status bits clear" path. Branches taken when a signal is present are not in it. All of it is `INFERRED` (emulated driver behaviour, not a wire capture).

Order, summarised (8-bit I²C addresses; map names from the ADV7604 public register map and the Linux `adv7604` driver):
1. **Constructor:** PCA9539A port 0: pin 0 := 1, pin 1 := 1, pin 0 := 0, pin 1 := 1 (all outputs). `INFERRED`: receiver reset / power-enable lines.
2. **Sub-map addresses:** IO map (0x40) registers 0xF4, 0xF5, 0xF6, 0xF7, 0xF8, 0xF9, 0xFA, 0xFB, 0xFC, 0xFD, 0xFE, 0xF3 get the 7-bit addresses 0x40, 0x3E, 0x38, 0x3C, 0x26, 0x32, 0x36, 0x34, 0x29, 0x22, 0x24, 0x42 (in bits 7:1). Doubled, these are the 8-bit addresses in the map table (§1.1): 0x80, 0x7C, 0x70, 0x78, 0x4C, 0x64, 0x6C, 0x68, 0x52, 0x44, 0x48, 0x84. This is the standard ADV7604 step that assigns I²C addresses to its sub-maps. From the public map: 0x6C = EDID, 0x68 = HDMI, 0x64 = repeater/KSV, 0x4C = AFE, 0x44 = CP.
3. IO 0x0C bit 5 := 1 (power control).
4. **EDID load** (§5.4): repeater (0x64) reg 0x77 bit 0 := 1, hot-plug low, 256 bytes to 0x6C, hot-plug pulse.
5. HDMI map (0x68) reg 0x01 bits 3–6 set, bit 7 clear; repeater 0x77 cleared; HDMI 0x5A bit 3; repeater 0x76 := 0xAC and further 0x77 bits; repeater 0x70–0x75 read and written back in pairs; repeater 0x77 stepped through 0x01, 0x02, 0x04, 0x08, 0x00. `INFERRED`: per-port EDID enables and source-physical-address setup.
6. **Input select** (`APP_SelectInput` `0x4a904`): polls HDMI 0x01; PCA9539A **port 0 pin 6** pulse 1 → 0 → 1 with 10 ms steps; another hot-plug pulse; HDMI 0x02 bit 3 := 0; the EDID is written a second time.
7. Operating-mode setup: IO 0x01 low nibble := 6, IO 0x00 := 0x02 (6 bits), IO 0x0B bit 2, IO 0x0C bit 1, IO 0x15 bits 1–4 cleared, HDMI 0x0D bit 7. `INFERRED` (public map): primary mode HDMI, video standard selection, output drive / tristate controls.
8. **ADI recommended HDMI settings** (`0x41a64`), HDMI map 0x68: 0x3D = 0x10, 0x3E = 0x39, 0x4E = 0x3B, 0x57 = 0xB6, 0x58 = 0x03, 0x8D = 0x18, 0x8E = 0x34, 0x93 = 0x8B, 0x94 = 0x2D, 0x96 = 0x01, plus a few more on 0x68, 0x4C (AFE) and 0x44 (CP). **Cross-check:** these ten values are identical to the "ADV7604 Register Settings Recommendations (rev. 2.5)" HDMI table in the Linux `adv7604` driver. This confirms 0x68 as the HDMI map and the trace's validity. `OBSERVED` match.
9. **Interrupt setup** (`0x45068`, `0x3dc90`): IO-map registers in 5-register blocks from 0x40 upwards (the ADV7604 interrupt raw / status / clear / mask layout) are read and written: masks programmed, status cleared. IO 0x41 is polled up to 46 times.
10. Poll pass with no signal: reads of status registers and a few writes in `0x3e73c` / `0x47700`. No video-path configuration happens without a signal.

**Implementation plan for the receiver** (decision to record at Phase 3): write our own ADV7604 set-up from the public register documentation (ADI register map, "Register Settings Recommendations", the Linux driver as an executable reference), ordered as above, and check it entry by entry against this trace. Do not replay the trace blindly: it is the no-signal path only.

### 5.6 Not yet recovered
- The signal-present path of the ADV7604 poll loop (mode detection → CP/HDMI configuration for the detected timing). Approach: read ADV7604 status on the real card at Phase 3 (read-only), and feed those values into the emulator to drive the same branches.
- VX8897 role and init.
- The PCA9539A pin map apart from port 0 pin 2 (hot-plug).

## 6. Input detection
_Not started._

## 7. Stream format

Source: the KS-pin reader object (`0x252e4` setup, `0x25638` submit, `0x25794` completion) and the parser `0x25c10` with helpers `0x26438`, `0x26554`, `0x265d0`, `0x26720`, `0x267bc`, `0x26958`. All facts below are `OBSERVED` in the parser logic. Whether the card actually produces them is `INFERRED` until a capture on the Mac confirms it.

### 7.1 Transfers
- 8 bulk IN transfers are kept outstanding. Size = `wMaxPacketSize × 32` = **32 KiB**, or `× 64` = 64 KiB in the other mode the setup selects. A second, simpler reader (`0x23a70`) uses 64 KiB. Either is a reasonable starting point.
- A transfer with status error increments a retry counter. After 11 consecutive errors the reader stops resubmitting.
- The parser keeps state across transfers: markers, headers and lengths may be split across buffer boundaries, and the parser buffers partial headers (4 or 5 bytes) between calls.

### 7.2 Markers
A marker is the 4 bytes **`00 FF FF cc`**, where `cc` is one of:
| `cc` | Name used here | Followed by |
|---|---|---|
| `0xC0` | start of video unit | 4-byte header |
| `0xC1` | end of video unit | 5-byte trailer |
| `0x58` ('X') | side-data block | 4-byte big-endian length L, then L bytes |
Any other `cc` value is not a marker. The search steps through the buffer looking for `FF FF` and then checks the byte before (`00`) and after (`cc`).

### 7.3 Video unit
```
00 FF FF C0  id  a  flags  ck1     ck1 = (id + a + flags + 0xC0) mod 256
<video payload bytes ...>          may span many USB transfers
00 FF FF C1  id  b  c  d  ck2      id must equal the header's id; ck2 = (id + b + c + d + 0xC1) mod 256
```
- A header or trailer whose checksum fails, or a trailer with a different `id`, resets the parser to "hunting" (state 0). Mismatched ids are counted.
- `flags` bit 0 = 1: progressive. Bit 0 = 0: interlaced field; then bit 7 = 1 means field 2, otherwise field 1, and the expected unit size is half a frame.
- The payload bytes between the end of the header and the start of the `C1` marker are copied, chunk by chunk, into the frame buffer. One unit = **one frame** (or one field). The driver counts payload bytes and compares the total against the expected frame size; a shortfall that is a multiple of 16 KiB is counted as a lost transfer.
- `a`, `b`, `c`, `d`: not used for framing by the driver. `OBSERVED` on the card: header `a` = 0x01; trailer `b` = 0x02, `c d` = 0x0438 (1080, the frame height; a top bit 0x10 in `c` appeared on the second unit).
- At the end of a buffer inside a unit, the parser holds back up to 4 trailing bytes that could be the start of a split `00 FF FF` marker.
- Note on stuffing: if video data itself could contain `00 FF FF C0/C1/58`, the format would need escaping. No escape handling exists in the parser. `INFERRED`: the card avoids those byte values in the payload, for example because YUV video in limited range never contains 0x00 or 0xFF. To check on real data.

### 7.4 Side-data block ('X')
- Accepted only right after a complete video unit (state after `C1`).
- 4-byte big-endian length L, then L bytes, which may cross transfers. They are passed to a second sink (`0x24a0c` → `0x21414` / `0x24ab0`) that has its own ring buffer.
- `INFERRED` (from size): this is the **audio**. On the card the block is 3220–3224 bytes per frame, which matches 48 kHz × 16-bit × stereo / 60 fps = 3200 bytes plus a little. Sample format still to confirm.

### 7.5 Unit order (state machine)
`hunt → C0 header → payload → C1 trailer → [X length + data] → C0 …`. A `C0` seen while a unit is still open is counted and restarts the unit.

### 7.6 Pixel format
The FPGA's default after `HardwareInit` is **UYVY 4:2:2** at 1920×1080 60p (§9). The format actually used is set from the format the application negotiated (`0x14608`, `OBSERVED`), just before `SetWorkMode`:
- width (and height for 720 and 1280) → `LFE_VI_RES`: 640→0, 720→1 (or 2 if height 576), 800→3, 1024→4, 1280→5/6/7/8 by height (720/768/800/1024), 1360→9, 1440→10, 1680→11, else 12 (1920).
- frame interval (100 ns units) → `LFE_VI_FR`: 333333→2 (30p), 200000→3 (50p), 400000→5 (25p), anything else→0 (60p).
- FourCC → reg 0x06: `YUY2`→1, `UYVY`→0, none (RGB)→8 with the bit-2 flag set.
So the host picks the pixel format.  `INFERRED`: UYVY, 2 bytes per pixel, so 4,147,200 bytes per 1080p frame. Limited-range YUV avoids 0x00/0xFF, which fits the absence of marker escaping (§7.3).

## 8. Audio
_Not started._

## 9. FPGA (Lattice ECP3) registers, version, "FPGA workaround"
I²C address 0x20, one-byte registers: write = `01 10 01 <reg> <val>`, read = `02 10 01 01 <reg>` with a 1-byte reply (`INFERRED` packet form, from §4.4 and §4.6).
| Reg | Name in driver logs | Use | Label |
|---|---|---|---|
| 0x00 | (GetVersion) | **FPGA version**, read first in `HardwareInit` | `OBSERVED` |
| 0x01 | `LFE_VI_RES` | input resolution code: 0 640×480, 1 720×480, 2 720×576, 3 800×600, 4 1024×768, 5 1280×720, 6 1280×768, 7 1280×800, 8 1280×1024, 9 1360×768, 10 1440×900, 11 1680×1050, 12 1920×1080 | `OBSERVED` |
| 0x02 | `LFE_VI_FR` | frame-rate code: 0 60p, 1 60i, 2 30p, 3 50p, 4 50i, 5 25p, 6 24p | `OBSERVED` |
| 0x05 | `REG_LFE_SYS_CTL` | read-modify-write, bit 1 set by `SetWorkMode` at stream start | `OBSERVED` |
| 0x06 | `REG_LFE_VI_CLR_FMT` | colour format: 8 RGB24, 1 YUY2, 0 UYVY (YUV444 has no code); then read-modify-write bit 2 from a flag | `OBSERVED` |
| 0x08 | (`SetInterPattern`) | written 3 at stream start, 1 at stream stop. The log name suggests a test-pattern / pipeline control | `OBSERVED` writes, meaning `GUESSED` |
| 0x80–0x89 | (`SetPWMMode`) | PWM / LED: `0x87 = 3`, `0x89 = 3`, then a sequence on 0x80/0x81/0x83/0x84/0x86 | `OBSERVED` writes, meaning `INFERRED` |

`HardwareInit` order (`0x3c858`) `OBSERVED`: read reg 0x00 → `SetVideoInputFormat(1920×1080, 60p, UYVY, 0)`: write 0x06 = 0, read 0x06, write 0x06 = value with bit 2 clear, write 0x01 = 12, write 0x02 = 0 → write 0x87 = 3, 0x89 = 3 → if device flag `+0x564` is 0: write 0x80 = 0x22, 0x81 = 0, 0x83 = 1, 0x84 = 0xF4, 0x86 = 0x21, 0x80 = 0x22, 0x81 = 100, 0x83 = 3, 0x84 = 0xE8, 0x86 = 0x22; else write 0x80 = 0x21, 0x81 = 100, 0x86 = 0x11.

Stream start (§4.5) adds: reg 0x08 = 3, then `SetWorkMode` (reg 0x05 |= 2). Stream stop: reg 0x08 = 1.

"FPGA workaround" (`0x46540`, run from the ADV7604 interrupt routine): if one of three counters on another object reaches 4 or more, the driver runs `0x147e8`, waits 100 ms, and runs `0x14608` (a re-initialisation). It is a recovery path, not something needed on every start (`INFERRED`).

## 10. HDCP and no-signal
_Not started. Strings: `HDCP authenticated`, `HDCP timer reach, reset !!`, `VSTATE_HDCPSet`. The `RXLIB_MvIsr` routine reads an ADV7604 map[5] (0x44) register and keeps its bit 7 as a status flag; to be decoded._

## 12. Corrections and additions (2026-11-20, audio and pass-through work)
- **Chip at 0x30 (bus 0) is a TI TLV320AIC3101 audio codec, not a VX8897.** `INFERRED`, strong (R11: page-0 reset values match the datasheet). It is the line-in ADC behind the GL730's "external" input. Its driver start-up for USB PID 0x0D00 is batch C1. The "VX8897 present" entry above is withdrawn. V2's writes to 0x30 (0x8A, 0x0D bit 7) were harmless to the codec.
- **DevConfig byte 0x13** (flash hardware-info block) lists the optional parts: bit 0 = TI codec, bit 1 = VX8897, bit 2 = GL730 mixer, bit 3 = ADV7511 transmitter. Byte 0x12 = 0x30 puts the codec on bus 0. The probes fit bits 0, 2, 3 set and bit 1 clear. `OBSERVED` (code) / `INFERRED` (board)
- **PCA9539A port 0 pins 0/1 are the audio-source mux**: (pin 0, pin 1) = (1, 0) HDMI, (0, 1) component. The driver picks it from the audio input pin (3 = HDMI, the default). `OBSERVED` (code), **confirmed by M1** (music captured). The HDMI bring-up must end with P0 = 0x71, not 0x72. Pins 3/4 (formerly "VX8897 mode/reset") have no known function on this board.
- **GL730 gain registers: 0x3F = mute, 0x00 = full** (G4). Layout: 0x45–0x4C = PC (USB) output, 0x4D–0x54 = TX (pass-through) output, pairs = external, game, ?, ?.
- **Audio in the stream**: `00 FF FF 58` side blocks carry 16-bit little-endian, stereo interleaved, 48 kHz PCM (about 3,200 bytes per frame at 60 fps). `OBSERVED`
- **ADV7511 HDMI transmitter** at 0x7A (packet memory 0x70, EDID 0x7E, CEC 0x78) drives HDMI OUT: batches T1–T5, supervision `rs_tx_poll` (`docs/batches/T-hdmi-transmitter.md`). Its CSC coefficient pairs latch on the low-byte write.
- **Video colour encoding** (measured with a test pattern, 2026-11-20): UYVY 4:2:2, **BT.709, full range**, with values limited to 1…254 (0x00/0xFF are marker bytes). `OBSERVED`

## 13. Board photo cross-check (2026-11-20)
Source: a photo of a GC550 "Ver. A" board (`08big.jpg`, from ixbt.com's GC550 review, supplied by the user; git-ignored). Chip markings read from the photo, `OBSERVED` (photo), compared with what we found on the card:
| Photo marking | Our finding | Agreement |
|---|---|---|
| Lattice **LFE3-17EA-6MG328C** (ECP3 FPGA) | FPGA at I²C 0x20; the driver's class name is `CLFE3` | yes |
| Cypress **CYUSB3014-BZX** (EZ-USB FX3) | USB 3 bridge, bulk EP 0x01/0x81/0x83 | yes |
| ADI **ADV7604 BBCZ-5** | HDMI receiver | yes |
| ADI **ADV7513 BSWZ** | HDMI transmitter; we called it "ADV7511-family" (chip ID reads 75 11). The ADV7513 is a lower-cost member of the same family | yes. Correction: it is an ADV7513 |
| NXP **PCA9539A** | GPIO expander at 0xE8 | yes |
| TI **AC3101** (TLV320AIC3101) | codec at 0x30 (R11) | yes, confirms R11 |
| **42L73C** (Cirrus Logic CS42L73 audio codec/mixer) | the chip at 0x94 that we called "GL730" after the driver's name | **yes**: the CS42L73 manual's mixer map (0x35–0x54, 6-bit attenuation, 0x3F = mute) matches our G1–G4 observations exactly (`docs/batches/V1-volume.md`) |
| Winbond 25Q-series SPI flash (U33, next to the FPGA) | not accessed, and never will be (flash rule) | n/a |
| 2 × TI **CDCE913** clock synthesisers, several **LVC244A** buffers | not addressed by us | n/a |
| Several small LEDs (D3–D6 area), two-colour | LED channel 1 = red, channel 2 = green (L2 test) | consistent |
| JTAG header (TDI/TDO/TMS/TCK), UART header (GND/RX/TX/5V) | not used, and must not be | n/a |

## 14. AVerMedia GC550/GC551 driver comparison (2026-11-20)
Input: `GC551_Win10logo_Drv_x64_V3.2803.64.132_Install.exe` (supplied by the user; SHA-256 `84181f89…4cb4`). It is an NSIS 2.46 installer. I unpacked it by parsing its archive blocks (raw deflate) in Python; nothing was run. The kernel driver is `avmu3_x64.sys` (SHA-256 `84b2c6de…abd4e6`, 1,150,760 bytes, INF `DriverVer 05/27/2020, 3.2803.64.132`). Its INF covers `USB\VID_07CA&PID_4710` (the GC550) and `PID_0551` (GC551). It does **not** cover the Ripsaw's `1532:0D00`. Copies are in `re/input/gc551/` (git-ignored). The Ghidra project is `~/Code/ripsaw-build/ghidra-gc551`.

Findings, compared with `Ripsawx64.sys` (`DriverVer 04/19/2017, 3.3007.64.78`; build path `gc550_razer`):
- **Same code base.** 161 of the Ripsaw driver's named methods also exist in the GC551 driver (`CLFE3`, `CRXADV7604`, `CPCA9539A`, `CVX8897`, `CryptoAT88`, the TI3101 codec routines). Builds and struct offsets differ, so a literal diff is meaningless. `OBSERVED`
- **Same FPGA register set.** Both write FPGA registers 0x01, 0x02, 0x05, 0x06, 0x07, 0x08, 0x22 and the LED block 0x80–0x87/0x89. Nothing new on the FPGA side. `OBSERVED`
- **Same "FPGA workaround".** `CRXADV7604::FPGAWRIsr` has the same logic as in the Ripsaw driver (§9): when one of three counters reaches 4, re-initialise, wait 100 ms, re-initialise. It is a separate function in the GC551 build and inline in the Ripsaw build. `OBSERVED`
- **New in GC551:**
  - `CRXADV7604::CheckTheFrameRate` tells 60 Hz from 59.94 Hz using the CP-measured line count for 1080p, 720p and 480p. It only affects the reported rate.
  - An `HDCPHandshake` registry option (default 1).
  - A "fast-switching" receiver option (`ConfigureFastSwitchOpt`, logging only here).
  - Extra debug output for drive strength and audio format.
  - The IT6603 code paths that the Ripsaw build left out (other boards).
  `OBSERVED`
- **Not found:** anything aimed at sources that send badly framed or unstable HDMI. That means no extra equaliser, TMDS or sync-filter writes tied to errors, and no different stream-error handling we could adopt. `INFERRED` (named code checked; unnamed stream-pin code not compared line by line).

Conclusion: the newer AVerMedia driver gives no new lever for the console-dock frame drops. They remain a known limitation (README). The practical lever is the USB hub the user found better.

Additional notes from the iXBT review (ixbt.com/divideo/avermedia-gc550.shtml, 10 July 2015, AVerMedia Live Gamer Extreme = GC550), as reported by the reviewer:
- The GC550 has one two-colour LED: blue = standby, red = recording. The Ripsaw's LED channels are red and green (L2 test), so the rebrand uses a different LED. Channel 1 = red matches the review's "recording" colour. `OBSERVED` (review) / `INFERRED` (comparison)
- HDMI pass-through works only while the card is powered over USB and running. Measured pass-through delay: 6 frames at 250 fps = **24 ms**. We haven't measured the Ripsaw's pass-through delay.
- Inputs listed: 1080p60/50/30/25/24, 1080i60/50, 720p60/50, plus lower modes; capture up to 1080p60. HDCP-protected recording is not supported (spec table). Both agree with our findings (interlaced modes are refused by libripsaw).
- The review has nothing on USB controller or hub compatibility, or on dropped frames.

## 15. FPGA reg 0x22 ("FPGA scaler"), static study D1
- Written only by `CLFE3::setEnableFPGAScaler` from a user property, and only when DevConfig 0x13 bit 1 (VX8897) is clear. The driver never sets it on its own. `OBSERVED`
- Bit 0 set: the driver reports half the input frame rate (60→30, 50→25, 30→15, 24→12). The frame size stays at the receiver's active size. So it is a frame-rate halver, not a downscaler. `INFERRED`, strong. Details: `docs/batches/D1-scaler-study.md`.

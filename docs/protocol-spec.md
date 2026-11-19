# Razer Ripsaw (1532:0D00) protocol specification

Living document, written in my own words from analysis of `Ripsawx64.sys` (v3.3007.64.78) and observations on the real card. No Razer code is copied here.

Labels: `OBSERVED` = seen directly (bytes in the file, command output). `INFERRED` = follows from evidence but not yet confirmed on the wire. `GUESSED` = plausible, no direct evidence. A `GUESSED` fact is never implemented as a default.

Addresses are file offsets in `Ripsawx64.sys` unless marked `VA` (image base 0x10000; `.rdata` and `.text` have VA offset = file offset, so VA = 0x10000 + offset).

No Windows USB trace exists (the user has no x64 PC), so wire-level facts are at best `INFERRED` until tested on the card.

## 0. Never-send list
These code paths exist in the driver. Nothing reached from them may ever be sent to the card, whatever the analysis shows:
| Driver code | Why |
|---|---|
| `CryptoAT88::*` (`CryptoFuse`, `ClearSecurityEEPROM`, `ClearConfigMemory`, `SetCryptoSerialNumber`, `CustomizeHWInit`, `CryptoSetCS`) | Atmel AT88 CryptoMemory. Fuse blowing is irreversible; clearing it may make the card refuse to work. Read-only use (`CryptoCheck`, `GetCryptoSerialNumber`) is also excluded until its requests are fully understood, because AT88 authentication changes the chip's state. |
| `Device::getHwInfoFromFX3Flash` and anything that writes FX3 SPI flash ("Change DevConfig value") | FX3 firmware and card configuration live there. A bad write bricks the USB side. |
| Any FPGA configuration or flash programming path | The FPGA bitstream is in onboard flash (`INFERRED`, §2). |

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
| Both IT6603 and ADV7604 code exist in one driver; which one this board actually has is open (the driver may serve several AVerMedia models) | | open |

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
| 0x01 | `01, addr7, mode, data[n]`; mode = 1, or 2 when addr8 = 0xA0 | none | `0x231e4` | I²C write, bus A (`addr7` = 8-bit address >> 1) | candidate, per target chip. **Writes to 8-bit address 0xA0 (EEPROM range) excluded** until the target is known |
| 0x03 | `03, addr7, 1, data[n]` | none | `0x231e4` | I²C write, bus B | candidate, per target chip |
| 0x02 | `02, addr7, wlen, rlen, wdata[wlen]` | `rlen` bytes | `0x22ffc` | I²C write-then-read, bus A (register read) | read-only probe candidate |
| 0x04 | `04, addr7, wlen, rlen, wdata[wlen]` | `rlen` bytes | `0x22ffc` | I²C write-then-read, bus B | read-only probe candidate |
| 0x05 | `05, data[n]`, then the driver waits 8 ms | none | `0xc0` slot `0x23f08` | unknown write | blocked (unknown) |
| 0x06 | `06, n` | `n` bytes | `0x23fe0` | unknown read | blocked until purpose known |
| 0x07 | `07, data[n]`, then 8 ms wait | none | `0x2412c` | unknown write | blocked (unknown) |
| 0x08 | `08` | none | `0x23e80` | unknown action | blocked (unknown) |
| 0x09 | `09, b` | none | `0x24204` | unknown, one argument | blocked (unknown) |
| 0x0B | `0B, a, b, c` | none | `0x22d88` | unknown, three arguments | blocked (unknown) |
| 0x0D | `0D, a2, a1, a0, lenH, lenL, data[len]` | none | `0x2339c` | **24-bit-address memory write: shaped like SPI flash programming** | **NEVER** |
| 0x15 | `15, b` | none | `0x2339c` (alt mode) | companion of 0x0D (shaped like a flash erase/command byte) | **NEVER** |
| 0x0E | `0E, a2, a1, a0, lenH, lenL` | `len` bytes | `0x2354c` | 24-bit-address memory read (shaped like flash read) | **NEVER** (CLAUDE.md: no flash-like traffic), unless the user explicitly approves |
| 0x16 | `16` | 1 byte | `0x2354c` (alt mode) | companion read (shaped like flash status) | **NEVER** |
| 0x0F | `0F, a, b` | none | `0x23708` | unknown, two arguments | blocked (unknown) |
| 0x0F | `0F, n, rec[n×5]` (n < 13), only if a device version field > 0x101 | 1 byte | `0x22dc4` | batched 5-byte records (register batch?). Same opcode as above, other layout | blocked (unknown) |
| 0x10 | `10, a` | none | `0x23708` (alt mode) | unknown | blocked (unknown) |
| 0x14 | `14` | none | `0x23c84` | unknown action | blocked (unknown) |
| 0x52 'R', 0x53 'S' | `52, b` / `53` | 1 byte | `0x22f88`, `0x22fc8` | never reach the wire (filtered out by `0x22e7c`) | n/a |
| 0x29, 0x2A | ? | ? | not found yet | | blocked |

### 4.5 Stream start/stop (`0x23838`, vtable slot 0xA0)
- Start: calls two methods on the FPGA/front-end object (`0x3d404(obj, 1)`, then `0x3cf04`), clears counters, then `0x23a70`: waits 100 ms and queues **8 bulk IN transfers of 0x10000 bytes** on the stream pipe. Each completion counts non-empty and zero-length transfers and resubmits (`0x23de8`). `OBSERVED`.
- Stop: marks stopping, ABORT_PIPE on the stream pipe, waits up to 5 s for outstanding transfers, waits 100 ms, then `0x3d404(obj, 0)`. `OBSERVED`.
- Open: where the received bytes are parsed. `0x23de8` does not touch the data, so frames are consumed elsewhere (KS pin path, `ParseAVerData`).

## 5. Initialisation order
_Not started._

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
- `a`, `b`, `c`, `d`: meaning unknown (not used for framing). `GUESSED`: counters or a timestamp.
- At the end of a buffer inside a unit, the parser holds back up to 4 trailing bytes that could be the start of a split `00 FF FF` marker.
- Note on stuffing: if video data itself could contain `00 FF FF C0/C1/58`, the format would need escaping. No escape handling exists in the parser. `INFERRED`: the card avoids those byte values in the payload, for example because YUV video in limited range never contains 0x00 or 0xFF. To check on real data.

### 7.4 Side-data block ('X')
- Accepted only right after a complete video unit (state after `C1`).
- 4-byte big-endian length L, then L bytes, which may cross transfers. They are passed to a second sink (`0x24a0c` → `0x21414` / `0x24ab0`) that has its own ring buffer.
- `GUESSED`: this is the **audio** (HDMI PCM, interleaved with video). Not yet confirmed; the sink class has no telling strings yet.

### 7.5 Unit order (state machine)
`hunt → C0 header → payload → C1 trailer → [X length + data] → C0 …`. A `C0` seen while a unit is still open is counted and restarts the unit.

### 7.6 Pixel format
Not yet known. The expected frame size comes from the mode set on the FPGA. Strings mention YUY2 and RGB24. To be settled by the init analysis and by a capture.

## 8. Audio
_Not started._

## 9. Status, errors, FPGA version, "FPGA workaround"
_Not started. Strings: `FPGA version = 0x%02X`, `Execute FPGA workaround`._

## 10. HDCP and no-signal
_Not started. Strings: `HDCP authenticated`, `HDCP timer reach, reset !!`, `VSTATE_HDCPSet`._

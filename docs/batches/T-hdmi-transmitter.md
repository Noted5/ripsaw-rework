# Batch T: HDMI transmitter (pass-through), discovery

Status: R9 approved and sent (2026-11-20). **T1 (106 writes to the transmitter) proposed, not approved.**

## Finding (static, 2026-11-20)
- The ADV7604 class contains a complete HDMI **transmitter** driver: `ADIAPI_TxIsr` (`0x51ad4`), `Tv_TxProcessRxEvents` (`0x534e0`), `TXAPI_SetPacketRepeat` (`0x542a4`), `APP_SendRxStatusToTx`/`APP_SendRxAudioInfoToTx`, and HDCP repeater handling (BKSV lists, EDID segments, HPD/MSEN). `OBSERVED` (strings, decompile)
- Its I²C map table (constructor `param_1[0x25]` = VA `0x714b4`) is **`7A 70 7E 78`**: main map, packet memory, EDID memory, CEC. `OBSERVED` (bytes in the .sys). These are the ADI ADV7511 family's default addresses. `INFERRED`
- The transmitter code only runs when ADV object `+0x118` is set. The device init sets it from **DevConfig byte 0x13 bit 3** (flash hardware-info block, decision 003). It is gated in `ThreadProc` (`ADIAPI_TxIsr` + `0x4ae84`) and in every receiver event (`App_TvNotificationEvent` → `APP_SendRxStatusToTx`). `OBSERVED`. The DevConfig fallback (3) has bit 3 clear, so with an unread DevConfig the driver would skip the TX. Our bring-up never touched it.
- **This explains the dark Lenovo:** an ADV7511 comes out of reset with its TX powered down (main reg 0x41 bit 6). `INFERRED` (ADI public docs, Linux `adv7511` driver)

## Emulated init (driver code, TX reads return 0)
`docs/raw/emu-tx-adv7511-2026-11-20.txt` (162 TX accesses). Highlights:
- `0x50d5c` writes 0x98 = 0x03, 0x9A = 0xE0, 0x9C = 0x30, 0x9D = 0x61, 0xA2 = 0xA4, 0xA3 = 0xA4, 0xE0 = 0xD0. These are the same "fixed registers" the Linux `adv7511` driver writes at power-up. Strong cross-check: the chip is an ADV7511-family transmitter. `INFERRED`, strong
- It sets the packet/EDID/CEC map addresses: 0x45 = 0x70, 0x43 = 0x7E, 0xE1 = 0x78.
- Power: 0x41 bit 6 set (power down) early, later 0x41 bit 6 cleared, then 0x41 = 0x10.
- Audio N = 0x001800 (6144, 48 kHz) into 0x01–0x03; audio input select 0x0A/0x0B/0x0C (I2S). So pass-through audio enters the TX over I2S, probably from the GL730 "TX" outputs. `INFERRED`
- Video input / output-format writes depend on TX status reads (HPD, MSEN), which the emulation returns as 0. **So this log is not yet the full sequence.** It needs a TX snapshot (R9) to emulate the connected-monitor path.

## R9 (proposed): read-only probe of the transmitter main map
- Packets: `02 3D 01 01 RR`, RR = 0x00–0xFF (bus 0, write-then-read one byte at 8-bit 0x7A).
- On an ADV7511 main-map reads have no side effects. The interrupt registers clear only on a write of 1. `INFERRED` (ADI docs)
- What it tells us: whether the chip exists (a NAK gives no reply, as seen with the receiver and with R8). Its identity: ADV7511 chip ID at 0xF5/0xF6 = 0x75 0x11, revision at 0x00. Its state: power-down bit, HPD/MSEN status in 0x42 with the Lenovo connected.
- Then: emulate the init with that snapshot, and propose the exact TX power-up as a reviewed write batch.

## R9 result (2026-11-20, `captures/transcripts/2026-11-20-040558-r9-txdump.txt`, snapshot `docs/raw/tx-snapshot-adv7511-2026-11-20.txt`)
- All 256 reads answered. **Chip ID 0xF5/0xF6 = 0x75 0x11: ADV7511**, revision 0x00 = 0x13. `OBSERVED` (ID meaning from ADI docs / Linux `adv7511`)
- **0x41 = 0x50: powered down** (bit 6). `OBSERVED`. This is why the Lenovo is dark. `INFERRED`, strong
- **0x42 = 0x70: hot-plug (bit 6) and monitor sense (bit 5) both high.** The ADV7511 sees the Lenovo. `OBSERVED`
- 0x96 = 0xC0 (HPD and monitor-sense interrupts pending). The "fixed" registers are at reset values (0x98 = 0x0B, 0x9A = 0x00, 0x9C = 0x5A, 0xA2/0xA3 = 0x80, 0xE0 = 0x80). Nothing has ever configured the chip. `OBSERVED`

## Emulation with the real TX state
`EmuAdv2` (`tools/ghidra/EmuAdv2.java`, now with a `set:` step), ADV object `+0x118` = 1. Calls: init `40390 40fe8 49254:1 4b900`, receiver ISR `46540 4f30c`, then `Tv_RxHousekeeping 506cc` + `ADIAPI_TxIsr 51ad4` + TX task `4ae84(2)` twice. Receiver reads come from the locked RX snapshot, TX reads from the R9 snapshot. The emulation ends with:
- 0x41 = 0x10 (**powered up**), 0xA1 = 0x00 (TMDS drivers on), 0x4B = 0x80 (AV mute cleared), 0xAF = 0x04 (DVI mode, HDCP off), input format 0x15 = 0x20 / 0x16 = 0x20 / 0x17 = 0x04 / 0x48 = 0x40, CSC block 0x18–0x2F, fixed registers set.
- **0xD5 bit 0 = 1 ("black image") stays set.** The driver's mute logic (`TXAPI_MuteOutput` `0x54158`, decided in `0x53f80`) clears it only after the TX PLL reports lock (0x9E bit 4) and a timer runs out. Timers do not run in the emulation. So T1 should give the Lenovo a **signal that shows black**. A one-write follow-up (T2: 0xD5 bit 0 := 0, the driver's unmute path `0x52f1c(0)`) should then show the picture. `INFERRED`
- HDCP: nothing in T1 enables HDCP encryption (0xAF bit 7 and bit 4 stay 0). The HDCP-protected-content rule is unaffected.

## Hazard found: I²C address overlap at 0x70 / 0x78
The ADV7604's own sub-maps are programmed (IO 0xF6/0xF7) to **0x70 (ESDP) and 0x78 (DPP)**. These are the ADV7511's packet-memory (0x45 = 0x70) and CEC (0xE1 = 0x78) addresses. The driver also moves the ADV7511's "fixed" address from 0x7C, which clashes with the ADV7604 InfoFrame map, to 0x9C (reg 0xF9). So it is aware of clashes. But T1 **leaves out all 31 packet-memory writes at 0x70** (zeroing an InfoFrame slot, not needed for a DVI picture). It touches no address other than 0x7A.

## T1 (proposed): ADV7511 power-up and configuration, 106 exact writes to 0x7A
Built from the emulated driver sequence. Every read-modify-write was resolved against the R9 snapshot. Writes that would not change the register were left out, except the interrupt-clear register 0x96 (write-1-to-clear), which keeps all of the driver's writes. Packet: `01 3D 01 RR VV`.
Guard: R9 read of 0xF5/0xF6 = 75 11 and 0x41 bit 6 = 1 (still powered down). Stop at the first unacknowledged write.
After: R9 dump (0x41, 0x42, 0x9E, 0xD5) and look at the Lenovo.
```
  0  01 3d 01 0a 00   bits 0x03 := 0x00  (FUN_00052a30)
  1  01 3d 01 0b 2e   bits 0x20 := 0x20  (FUN_00052a30)
  2  01 3d 01 a1 40   bits 0x40 := 0x40  (FUN_000527c0)
  3  01 3d 01 a1 c0   bits 0x80 := 0x80  (FUN_000527c0)
  4  01 3d 01 d6 01   bits 0x01 := 0x01  (FUN_000527c0)
  5  01 3d 01 d5 01   bits 0x01 := 0x01  (FUN_00052f1c)
  6  01 3d 01 a1 fc   bits 0x3c := 0x3c  (FUN_00054158)
  7  01 3d 01 4b 80   bits 0xc0 := 0x80  (FUN_00050fcc)
  8  01 3d 01 0c 80   bits 0x3c := 0x00  (FUN_00052c24)
  9  01 3d 01 44 71   bits 0x08 := 0x00  (FUN_00051158)
 10  01 3d 01 44 31   bits 0x40 := 0x00  (FUN_00051158)
 11  01 3d 01 44 11   bits 0x20 := 0x00  (FUN_00051158)
 12  01 3d 01 70 00   bits 0x07 := 0x00  (FUN_00053eb0)
 13  01 3d 01 71 00   bits 0x1f := 0x00  (FUN_00053eb0)
 14  01 3d 01 02 18   block  (FUN_00041864)
 15  01 3d 01 03 80   block  (FUN_00041864)
 16  01 3d 01 0d 00   bits 0x1f := 0x00  (FUN_00052ae4)
 17  01 3d 01 0c c0   bits 0x40 := 0x40  (FUN_00052ae4)
 18  01 3d 01 15 20   bits 0xf0 := 0x20  (FUN_00053c24)
 19  01 3d 01 03 00   block  (FUN_00041864)
 20  01 3d 01 4b 40   bits 0xc0 := 0x40  (FUN_00052614)
 21  01 3d 01 41 10   bits 0x40 := 0x00  (FUN_00050d5c)
 22  01 3d 01 16 20   write  (FUN_00050d5c)
 23  01 3d 01 48 40   write  (FUN_00050d5c)
 24  01 3d 01 96 c0   write  (FUN_00050d5c)
 25  01 3d 01 98 03   write  (FUN_00050d5c)
 26  01 3d 01 9c 30   write  (FUN_00050d5c)
 27  01 3d 01 9d 61   write  (FUN_00050d5c)
 28  01 3d 01 a2 a4   write  (FUN_00050d5c)
 29  01 3d 01 a3 a4   write  (FUN_00050d5c)
 30  01 3d 01 af 04   write  (FUN_00050d5c)
 31  01 3d 01 ba c0   write  (FUN_00050d5c)
 32  01 3d 01 e0 d0   write  (FUN_00050d5c)
 33  01 3d 01 f9 9c   write  (FUN_00050d5c)
 34  01 3d 01 9a e0   write  (FUN_00050d5c)
 35  01 3d 01 fd e0   write  (FUN_00050d5c)
 36  01 3d 01 fe 80   write  (FUN_00050d5c)
 37  01 3d 01 a1 bc   bits 0x40 := 0x00  (FUN_00050d5c)
 38  01 3d 01 a1 3c   bits 0x80 := 0x00  (FUN_00050d5c)
 39  01 3d 01 d6 00   bits 0x01 := 0x00  (FUN_00050d5c)
 40  01 3d 01 56 08   bits 0x0f := 0x08  (FUN_00050d5c)
 41  01 3d 01 ba d0   bits 0x10 := 0x10  (FUN_00050d5c)
 42  01 3d 01 0c c4   bits 0x3c := 0x04  (FUN_00052614)
 43  01 3d 01 0b ae   bits 0x80 := 0x80  (FUN_00052614)
 44  01 3d 01 e2 01   bits 0x01 := 0x01  (FUN_00052614)
 45  01 3d 01 44 01   bits 0x10 := 0x00  (FUN_00051158)
 46  01 3d 01 d5 11   bits 0x10 := 0x10  (FUN_0005107c)
 47  01 3d 01 d6 08   bits 0x08 := 0x08  (FUN_0005107c)
 48  01 3d 01 a1 00   bits 0x3c := 0x00  (FUN_0005107c)
 49  01 3d 01 d5 01   bits 0x10 := 0x00  (FUN_0005107c)
 50  01 3d 01 d6 00   bits 0x08 := 0x00  (FUN_0005107c)
 51  01 3d 01 94 86   write  (FUN_00051994)
 52  01 3d 01 95 40   write  (FUN_00051994)
 53  01 3d 01 94 c6   write  (FUN_00051994)
 54  01 3d 01 4b 80   bits 0xc0 := 0x80  (FUN_000536dc)
 55  01 3d 01 0b 8e   bits 0x20 := 0x00  (FUN_00052a30)
 56  01 3d 01 70 01   bits 0x07 := 0x01  (FUN_00053eb0)
 57  01 3d 01 71 0a   bits 0x1f := 0x0a  (FUN_00053eb0)
 58  01 3d 01 70 00   bits 0x07 := 0x00  (FUN_00053eb0)
 59  01 3d 01 71 00   bits 0x1f := 0x00  (FUN_00053eb0)
 60  01 3d 01 96 80   write  (FUN_00051a78)
 61  01 3d 01 a1 3c   bits 0x3c := 0x3c  (FUN_00052614)
 62  01 3d 01 4b 40   bits 0xc0 := 0x40  (FUN_00052614)
 63  01 3d 01 96 c0   write  (FUN_00050d5c)
 64  01 3d 01 ba c0   write  (FUN_00050d5c)
 65  01 3d 01 ba d0   bits 0x10 := 0x10  (FUN_00050d5c)
 66  01 3d 01 d5 11   bits 0x10 := 0x10  (FUN_0005107c)
 67  01 3d 01 d6 08   bits 0x08 := 0x08  (FUN_0005107c)
 68  01 3d 01 a1 00   bits 0x3c := 0x00  (FUN_0005107c)
 69  01 3d 01 d5 01   bits 0x10 := 0x00  (FUN_0005107c)
 70  01 3d 01 d6 00   bits 0x08 := 0x00  (FUN_0005107c)
 71  01 3d 01 94 86   write  (FUN_00051994)
 72  01 3d 01 94 c6   write  (FUN_00051994)
 73  01 3d 01 4b 80   bits 0xc0 := 0x80  (FUN_000536dc)
 74  01 3d 01 18 aa   block  (FUN_00052874)
 75  01 3d 01 19 f7   block  (FUN_00052874)
 76  01 3d 01 1a 08   block  (FUN_00052874)
 77  01 3d 01 1b 00   block  (FUN_00052874)
 78  01 3d 01 1e 1a   block  (FUN_00052874)
 79  01 3d 01 20 1a   block  (FUN_00052874)
 80  01 3d 01 21 6a   block  (FUN_00052874)
 81  01 3d 01 22 08   block  (FUN_00052874)
 82  01 3d 01 23 00   block  (FUN_00052874)
 83  01 3d 01 24 1d   block  (FUN_00052874)
 84  01 3d 01 25 50   block  (FUN_00052874)
 85  01 3d 01 26 04   block  (FUN_00052874)
 86  01 3d 01 27 22   block  (FUN_00052874)
 87  01 3d 01 2a 08   block  (FUN_00052874)
 88  01 3d 01 2b 00   block  (FUN_00052874)
 89  01 3d 01 2c 0d   block  (FUN_00052874)
 90  01 3d 01 2d db   block  (FUN_00052874)
 91  01 3d 01 2e 19   block  (FUN_00052874)
 92  01 3d 01 2f 12   block  (FUN_00052874)
 93  01 3d 01 17 04   bits 0x04 := 0x04  (FUN_000543a0)
 94  01 3d 01 3b c0   bits 0x60 := 0x40  (FUN_000543a0)
 95  01 3d 01 52 00   bits 0x07 := 0x00  (FUN_000543a0)
 96  01 3d 01 53 00   bits 0x1f := 0x00  (FUN_000543a0)
 97  01 3d 01 56 00   block  (FUN_000543a0)
 98  01 3d 01 15 00   block  (FUN_00051680)
 99  01 3d 01 03 80   block  (FUN_00041864)
100  01 3d 01 15 20   bits 0xf0 := 0x20  (FUN_00053c24)
101  01 3d 01 03 00   block  (FUN_00041864)
102  01 3d 01 0c c0   bits 0x3c := 0x00  (FUN_00052c24)
103  01 3d 01 0b 0e   bits 0x80 := 0x00  (FUN_00052c24)
104  01 3d 01 96 40   write  (FUN_00051a78)
105  01 3d 01 96 40   write  (FUN_00051a78)
```

## T1 result (approved by the user 2026-11-20, sent)
- `ripsawctl txinit --send`: guard passed (ID 75 11, 0x41 bit 6 set). **106/106 writes acknowledged, 0 refused** (`captures/transcripts/2026-11-20-041432-txinit.txt`). `OBSERVED`
- Read-back 1 s later (`captures/transcripts/2026-11-20-041432-tx-after.txt`), `OBSERVED`:
  - 0x41 = 0x10: **powered up** (bit 6 clear)
  - 0x42 = 0x70: HPD and monitor sense still high
  - **0x9E = 0x16: bit 4 set.** The driver waits for this bit before unmuting (`0x53f80`); read as "TX PLL locked". `INFERRED` (Linux names 0x9E `PLL_STATUS` without bit definitions)
  - 0xD5 = 0x01: black image on, as the emulation predicted
  - 0xA1 = 0x00 (TMDS on), 0x4B = 0x80 (Linux: "AV mute disable"), 0xAF = 0x04 (DVI mode, HDCP off), 0xD6 = 0x00 (HPD source "both"), 0x96 = 0x24 (pending interrupts)
- Linux `adv7511` cross-check (torvalds master, `adv7511.h` / `_drv.c` / `_audio.c`): 0x41 bit 6 = power down; 0x42 bits 6/5 = HPD / monitor sense; 0xAF bit 1 = HDMI (1) vs DVI (0); 0x4B bit 7 = AV mute off. The fixed registers match T1, except 0xF9 (Linux 0x00, driver 0x9C, to avoid the 0x7C clash) and Linux's extra {0x55, 0x02}. **0xD5 is not defined in Linux; its reset default is 0x00.** The datasheets in the project folder (UG-235, ADV7511 brief) have no register map.

## T2 (proposed): unmute, one write
`01 3D 01 D5 00` (0xD5 := 0x00). This is the driver's unmute path (`TXAPI_MuteOutput` → `0x52f1c(0)` clears bit 0 when the mute flags are clear, after PLL lock), and it is the chip's reset default. `INFERRED`. Undo: `01 3D 01 D5 01` (already in T1).
Expected: the Lenovo shows the Mac's picture (DVI, no audio yet). HDMI mode and audio on the pass-through are later steps (0xAF bit 1, the audio packet enables in 0x44, N/CTS), still to be traced.

## After T1: the Lenovo shows solid bright green (user, 2026-11-20)
First light on the pass-through: the monitor now gets a signal. `OBSERVED` by the user.
Why green: 0x18 = 0xAA (bit 7 set) turns the transmitter's colour-space converter on, with YCbCr → RGB coefficients (0x18–0x2F from T1). The "black image" (0xD5 bit 0) feeds the converter zero-valued samples. Y = Cb = Cr = 0 through a YCbCr → RGB matrix gives R and B below zero, clipped to 0, and a large positive G, so the screen is green. `INFERRED`. It also means the real video into the transmitter is expected as YCbCr, which matches the receiver's UYVY output.

## T2 result (approved by the user 2026-11-20, sent)
- Guard passed (ID 75 11, powered, 0xD5 = 0x01). Write acknowledged (`captures/transcripts/2026-11-20-041811-txunmute.txt`). Read-back: **0xD5 = 0x00**. Everything else is unchanged from after T1: powered, PLL locked (0x9E = 0x16), HPD + monitor sense (0x42 = 0x70). `OBSERVED` (`-041811-tx-after-t2.txt`)

## After T2: picture, but wrong colours and speckle; dark again after a monitor power cycle (user, 2026-11-20)
- The Lenovo showed the Mac desktop: shapes are right, but the colours are posterised green/orange with coloured speckle (user photo, not committed). `OBSERVED`
- After the user switched the monitor off and on, it stayed dark. Read-back (`captures/transcripts/2026-11-20-042337-tx-after-monoff.txt`): **0x41 = 0x50 (powered down again)**, 0x42 = 0x50 (HPD high, monitor sense low). The input format, CSC, 0xD5, 0xAF, 0xF9 and 0x4B registers are all back at their R9 (reset) values. Only the fixed registers (0x98, 0x9A, 0x9C, 0x9D, 0xA2, 0xA3, 0xE0) and 0x94/0xE2 kept T1's values. `OBSERVED`. So **a hot-plug drop resets the ADV7511**, and the driver redoes the set-up from its TX interrupt handler. Our code must watch HPD (0x42 bit 6 / 0x96 bit 7) and re-run the TX set-up. `INFERRED`

### Cause of the bad colours: wrong video-input format (T1 came from an incomplete emulation path)
- T1 left the input format as written by `0x52614` at power-up: `0x51344(depth 12, input ID 0, style 1, justify 2, reverse 1)` → 0x15 low nibble 0 (24-bit 4:4:4), 0x16 = 0x20, 0x48 = 0x40. `OBSERVED` (decompile)
- When the receiver reports an AVI InfoFrame, the driver runs `TXAPI_SendAVInfoFrame` (`0x543a0`). For an HDMI input (op mode `+0x504` in 2..4) it calls **`0x51344(8, 1, 1, 2, 0)`, with fixed arguments that do not depend on the InfoFrame**. `OBSERVED`. That path did not run in the emulation (no AVI InfoFrame data).
- `0x51344`'s look-up tables (`OBSERVED`) turn this into: **0x15[3:0] := 1** (input ID 1 = YCbCr 4:2:2, 16-bit bus, separate syncs, per ADI's input-ID numbering), **0x16[5:4] := 3** (8-bit), 0x16[3:2] := 0 (style), 0x16[1] := 0, **0x48[4:3] := 0**, **0x48[6] := 0** (bit order not reversed).
- This fits the receiver's output: IO 0x03 = 0x80 (16-bit 4:2:2 SDR), the same bus that feeds the FPGA its UYVY. Reading a 4:2:2 bus as 24-bit 4:4:4 produces exactly the luma contours and chroma speckle in the photo. `INFERRED`, strong
- Still open: the CSC matrix. T1's coefficients (0x18 = 0xAA, A1 = 0x0AF7 ≈ 1.37) look like BT.601 YCbCr → RGB. For 1080p the driver picks the BT.709 set (`uVar7 = 4` when height ≥ 720; the emulation had height 0). Colours may be slightly off until that is fixed. It needs the AVI InfoFrame (ADV7604 InfoFrame map 0x7C, not yet readable), so a separate read proposal will follow.

## T3 (proposed): input-format fix, 3 writes, run after T1 + T2
```
01 3d 01 15 21   0x15: input ID 1 (was 0x20; audio-rate nibble 0x2 kept)
01 3d 01 16 30   0x16: 8-bit, style 1, output RGB 4:4:4 (was 0x20)
01 3d 01 48 00   0x48: justify / bit order (was 0x40)
```
Because the chip was reset by the monitor power cycle, the full bring-up is **T1 (106, unchanged) → T2 (1) → T3 (3)**. T1/T2 are already approved. T1's guard (powered down, ID 75 11) holds now, and the state matches the R9 snapshot on every register T1 depends on. Undo for T3: T1's own values (0x15 = 0x20, 0x16 = 0x20, 0x48 = 0x40) are on the allowlist.

## T3 result (approved by the user 2026-11-20, sent as T1 → T2 → T3)
- T1: 106/106 OK. T2: OK. T3: 3/3 OK. 0 refused in all four transcripts (`captures/transcripts/2026-11-20-124558-tx*.txt`). `OBSERVED`
- Read-back: 0x41 = 0x10 (powered), 0x42 = 0x70 (HPD + monitor sense), 0x9E = 0x16 (PLL lock bit set), 0xD5 = 0x00, **0x15 = 0x21, 0x16 = 0x30, 0x48 = 0x00**. `OBSERVED`

## After T3: correct picture, no artifacts, red tint over everything (user, 2026-11-20)
**Cause found: one CSC coefficient never took effect.**
- The CSC block T1 uses is the driver's table entry "in 3 → out 0" (VA `0x6bf48`; table of 24 matrices at `0x6c1a0`, chosen by `0x52874`). It is YCbCr (BT.601, full range) → RGB: R = Y + 1.371·Cr + A4, G = Y − 0.698·Cr − 0.336·Cb + B4, B = Y + 1.732·Cb + C4. `OBSERVED` (decoded table)
- Read-back of the chip: every coefficient matches the table **except A4, the red offset**. The table has 0x1E/0x1F = `1A 84` (A4 = −2808 after scaling); the chip reads `1C 84` (−1784, the reset value). The transcript shows T1 did write `0x1E := 0x1A` and the write was acknowledged (`2026-11-20-124558-txinit.txt` line 172). Then it reads back 0x1C. `OBSERVED`
- Why: T1 was built by dropping writes that would not change a register. 0x1F (A4 low byte) already held 0x84, so its write was dropped. ADI's coefficient registers latch the 13-bit value when the **low byte** is written, so a high-byte write alone is ignored. Every other pair had its low byte written and took effect. `INFERRED`, strong: it is the only pair with a high-byte write but no low-byte write, and the only coefficient that is wrong.
- Effect: the red offset is about 1,024 / 4,096 too weak, so red is lifted by about 64 / 255 everywhere. That is a red tint over the whole screen, as seen. `INFERRED`

## T4 (proposed): latch the red offset, 2 writes
```
01 3d 01 1e 1a   A4 high (already in T1)
01 3d 01 1f 84   A4 low: same value as now; the write latches the pair
```
T1's table also gets `{0x1F, 0x84}` inserted right after `{0x1E, 0x1A}`, which restores the driver's own write. The lesson: when compacting a driver sequence, never drop the low byte of a multi-byte coefficient. Guard: chip powered, 0x1E reads 0x1C.
Still open after T4: BT.601 vs BT.709. For 1080p the driver would pick the "in 4" matrix (VA `0x6a038`: 1.540 / −0.459 / −0.183 / 1.816, BT.709 full range), depending on the AVI InfoFrame and the receiver's own conversion. If small hue errors remain after T4, that is the next thing to check.

## T4 result (approved by the user 2026-11-20, sent)
- Guard passed (powered, 0x1E = 0x1C). Both writes acknowledged, 0 refused (`captures/transcripts/2026-11-20-124958-txcsc.txt`).
- Read-back 0x18–0x2F = `aa f7 08 00 00 00 1a 84 1a 6a 08 00 1d 50 04 22 00 00 08 00 0d db 19 12`, **identical to the driver's table entry**. 0x1E now reads 0x1A. `OBSERVED`. This confirms the latch-on-low-byte behaviour (`INFERRED` → strong).
- T1's table now has 107 entries (`{0x1F, 0x84}` follows `{0x1E, 0x1A}`). A unit test checks the pair stays together.

## Result: HDMI pass-through works (user, 2026-11-20)
After T1 → T2 → T3 → T4 the Lenovo shows the Mac desktop with **correct picture and correct colours, no artifacts**. `OBSERVED` by the user. Capture over USB keeps running alongside it.

Known limits (next steps):
- **Monitor power cycle / HPD drop resets the ADV7511.** Our code must watch 0x42 bit 6 / 0x96 bit 7 and re-run T1 → T2 → T3 (T1 now includes T4's fix). Not automated yet.
- **DVI mode, no audio** on the pass-through (0xAF bit 1 = 0, no audio packets). HDMI mode + audio need the driver's EDID/AVI-dependent path (sink EDID through EDID map 0x7E, audio N/CTS, 0x44 packet enables).
- CSC is the driver's BT.601 full-range set. Colours look right to the user. The driver's choice for 1080p (BT.709) is still to be traced.
- `scripts/ripsaw-up.sh` does not include G1–G3 and T1–T4 yet.

## Hot-plug supervision test (2026-11-20, `captures/transcripts/2026-11-20-130209-txwatch.txt`)
`ripsawctl txwatch 240` polls 0x41/0x42 once a second (`rs_tx_poll`, `src/core/tx.c`). The user switched the Lenovo off and on. **The picture came back with correct colours** (user). `OBSERVED`. Timeline:
- 13:02:49: monitor off. 0x42 0x70 → 0x50 (monitor sense drops, HPD stays high). The chip stays powered (0x41 = 0x10). Nothing sent.
- 13:02:55: monitor on. The chip is found **powered down** (0x41 = 0x50) with HPD + monitor sense (0x70). So the reset follows the hot-plug re-assert, and a 1 s poll catches it. The guard passes and the bring-up starts.
- 13:02:56: T1 (107) + T2 + T3 done in **1.04 s** (about 9 ms per write). Then 0x41 = 0x10, 0x42 = 0x70, steady.
- 1 re-init, 107 T1 writes logged, **0 refused**.
The same poll runs every second inside `ripsawctl run` (switch off with `RS_TX_WATCH=0`).

## Pass-through audio: what the driver does (static, 2026-11-20)
- **HDMI vs DVI** is set by `0x54a04(hdmi)`: HDMI → 0xAF bit 1 := 1; DVI → 0xAF bit 1 := 0 and 0x16 bit 0 := 0. `OBSERVED`. DVI mode carries no audio, so this is the first requirement.
- The decision comes from the **monitor's EDID**. `Tv_TxNotification` event 4 (`0x53218`) gets the 256-byte sink EDID that the ADV7511 has read. `0x54d34` parses it, and `DAT_000b1aa4` = "sink has an HDMI vendor block" → `0x54a04`. `OBSERVED`. `0x548a0` keeps the mode in step after that.
- **The same event also rewrites the EDID the Mac sees** (repeater behaviour). It sets receiver repeater 0x77 bit 0, pulls hot-plug low (PCA9539A P0 pin 2), builds a merged EDID (`0x54ff4`, Lenovo + Ripsaw), writes it into the ADV7604 EDID map 0x6C byte by byte, and pulses hot-plug (`0x153e4`). `OBSERVED`. **Not proposed:** it would change what macOS sees, and E-EDID only allows the verified Ripsaw image. Our EDID already advertises audio, so the Mac already sends it.
- Audio set-up toward the TX follows the receiver's audio events (`APP_SendRxAudioInfoToTx` `0x4b07c`): N/CTS, I2S enables 0x0C[5:2], source 0x0A, sample rate 0x15[7:4], packet enables 0x44. Still to trace and emulate.
- The ADV7511 has already read the Lenovo's EDID: 0x96 bit 2 (EDID ready, per Linux) was set after T1. `OBSERVED`

## R10 (proposed): read the monitor's EDID from the ADV7511 EDID memory
- Packets: `02 3F 01 01 RR`, RR = 0x00–0xFF (8-bit 0x7E, the ADV7511 EDID map set by T1's 0x43 = 0x7E; no clash with the ADV7604's maps).
- Read-only RAM buffer, no side effects. `INFERRED` (ADI)
- What it tells us: whether the Lenovo is an HDMI sink (vendor block) and **whether it accepts audio at all** (CEA audio data block / basic-audio flag). It is also the input the driver's code needs for the emulation.

## R10 result (approved by the user 2026-11-20, `captures/transcripts/2026-11-20-132057-r10-lenovo-edid.txt`)
- 256 bytes read, both block checksums valid. Monitor "LEN T27i-10", 1920×1080 preferred. `OBSERVED`
- CEA block: **basic audio supported** (byte 3 = 0xF1, bit 6), YCbCr 4:4:4/4:2:2 supported. **Audio data block: LPCM, 2 channels, 32/44.1/48 kHz, 16/20/24-bit.** **HDMI vendor block (OUI 00-0C-03) present: an HDMI sink.** `OBSERVED`. This matches the user's report: headphone jack, no speakers.

## Emulating the driver's audio switch-on
`EmuAdv2` gained three steps: `callbuf:` (pointer argument from a file), `time:` (simulated `KUSER_SHARED_DATA` system time, so the driver's mute timers run), and `mem:` (force a driver global). Sequence: the T1-equivalent init → TX tasks with time advancing → **`Tv_TxNotification(4, Lenovo EDID)`** → RX audio info `0x4b07c` (default N = 6144) → TX tasks → audio-unmuted state (`DAT_000b1abc` = 0) → **`0x53e14`** (the driver's audio enable/disable). `out/emu_audio3.txt`.
- The EDID event sets **0xAF bit 1 (HDMI mode)**: 0x04 → 0x06 (`0x54a04`). `OBSERVED` (emulated driver code)
- With time advancing, the video mute clears (0xD5 bit 0 → 0, as T2 did). The driver's audio-mute bit only clears through further timers that the emulation does not fully reach, hence the forced global. `INFERRED`
- `0x53e14` with audio unmuted writes: **0x0B bit 7 := 1** (`0x52c24`, table entry 5), **0x0C[5:2] := 0x1** (I2S input 0 enabled, `0x51754`), **0x44 bits 3, 6, 5 := 1** (audio InfoFrame, N/CTS, audio sample packets, `0x51158`). The bit names come from Linux `adv7511`; the values are the driver's. N = 0x001800 (48 kHz) and 0x15[7:4] = 2 (48 kHz) are already set by T1. The audio InfoFrame body stays zero ("refer to stream header", valid). `OBSERVED` / `INFERRED`
- Note: Linux calls 0x0B bit 7 "S/PDIF enable". The Windows driver sets it together with I2S0. We follow the driver.

## T5 (proposed): HDMI mode + audio on the pass-through, 6 writes, in driver order
```
01 3d 01 af 06   HDMI mode (DVI -> HDMI); HDCP stays off
01 3d 01 0b 8e   0x0B bit 7
01 3d 01 0c c4   I2S input 0 enable
01 3d 01 44 09   audio InfoFrame packet
01 3d 01 44 49   + N/CTS packet
01 3d 01 44 69   + audio sample packets
```
Guard: powered (0x41 = 0x10), HPD + monitor sense, 0xAF = 0x04, 0x0B = 0x0E, 0x0C = 0xC0, 0x44 = 0x01. Undo: T1's values (0xAF 0x04, 0x0B 0x0E, 0x0C 0xC0, 0x44 0x01) are already approved.
Test: headphones in the Lenovo's jack, Mac output on "Razer Ripsaw", play music. The audio source into the ADV7511's I2S is probably the GL730 "TX" mix (`INFERRED`). If the picture stays but there is no sound, that also says the GL730 output is silent, which is the same problem as the capture audio.
If it works, T5 joins the automatic bring-up after T3.

## T5 result (approved by the user 2026-11-20, sent)
- Before T5 the user confirmed the setup: headphones in the Lenovo's jack, Mac output "Razer Ripsaw", Spotify playing, normal picture, no sound (DVI). `OBSERVED`
- Guard passed. 6/6 writes acknowledged, 0 refused (`captures/transcripts/2026-11-20-132813-txaudio.txt`).
- Read-back 2 s later (`-132813-tx-after-t5.txt`), `OBSERVED`: 0xAF = 0x06 (HDMI), 0x0B = 0x8E, 0x0C = 0xC4, 0x44 = 0x69. Still powered, HPD + monitor sense.
  - **Measured CTS 0x04–0x06 = `2 44 15` = 148,501.** This is the ADV7511's automatic CTS for N = 6144 at 148.5 MHz, i.e. 48 kHz. The TX sees a 48 kHz audio clock on its input. `INFERRED` (Linux: CTS readback registers)
  - 0x96 = 0x34: bit 4 is new (Linux: `INT0_AUDIO_FIFO_FULL`). Audio data is reaching the TX's FIFO. `INFERRED`

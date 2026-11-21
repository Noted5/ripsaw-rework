# D1 study: is there a 720p downscaler on the card? (static analysis only)

Status: **study only.** Nothing was sent to the card. No allowlist change is proposed.

## Question
Earlier I listed "720p downscale on the card (FPGA reg 0x22)" as a candidate feature. Can the Ripsaw shrink 1080p to 720p in hardware before USB?

## Evidence (Ripsaw driver, Ghidra project `~/Code/ripsaw-build/ghidra`, described in my own words)
- **FPGA reg 0x22** is written in exactly one place: `CLFE3::setEnableFPGAScaler` (`0x3d518`), which writes the value it is given. `CLFE3::getEnableFPGAScaler` (`0x3d49c`) reads 0x22 and uses **bit 0 only**. `OBSERVED`
- Its only caller is a kernel-streaming property handler (`0x1f5e8`) that the Windows app calls. Values 0 or 1 go to reg 0x22, but **only when DevConfig byte 0x13 bit 1 is clear** (no VX8897). With bit 1 set, the value goes to the VX8897 mode field instead. Spec §12 says this board has no VX8897, so here the toggle reaches reg 0x22. `OBSERVED` (code) / `INFERRED` (board)
- The driver never sets reg 0x22 on its own: not at bring-up, not at stream start, not on a mode change. `OBSERVED`
- **What it changes.** The frame-interval function (`0x15a28`) reads reg 0x22 bit 0. When the bit is set, it reports **half the input frame rate**: 60→30, 50→25, 30→15, 25→12.5, 24→12 fps (and so on for the PC rates 70/72/75/85). The **frame size does not change**: the stream's buffer size is always the active width × height × 2 from the receiver (`0x22154`), whatever the scaler bit says. `OBSERVED` (code)
- So reg 0x22 is a **frame-rate halver** (the FPGA drops every other frame). It is not a spatial downscaler, despite its name. `INFERRED`, strong.
- The real resolution converter in this driver family is the **VX8897** (`CVX8897::SetParam`, 14 register tables named like `1920_1080_60P → …_30P`, used when the registry "Rate" says USB bandwidth is short). This board doesn't have that chip: address 0x30 holds the TI codec (R11). `OBSERVED`
- The receiver's "Enable Scaler / BYPASS Scaler" log lines (`CRXADV7604::GetInputResolution`) only concern SD inputs ≤ 720×576 (pixel repetition). They don't downscale HD either. `OBSERVED` (strings + branch)

## Answer
**No.** This board has no hardware 1080p→720p downscale. OBS's own scaling (Output resolution, or a Scale filter) remains the way to get 720p. It runs on the GPU, so the cost is small.

What exists is a **1/2 frame-rate mode** (reg 0x22 bit 0). It would halve USB traffic, from about 249 MB/s to 124 MB/s at 1080p60. But:
- It would not help the remaining drops, which come from the console dock's HDMI signal, not from USB bandwidth (hub study, spec §13).
- 124 MB/s is still far above what USB 2.0 carries (~40 MB/s in practice), so the direct USB 2.0 port still wouldn't work.
- OBS can already record or stream at 30 fps from a 60 fps source.

So I'm not proposing a batch for it. If you want it anyway, it would need a read of reg 0x22 (new read rule) and the two writes `01 10 01 22 01` / `01 10 01 22 00`, each approved first.

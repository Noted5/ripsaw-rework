# Batch L3: LED brightness slider (proposal)

Status: **proposal, waiting for the user's approval.** Nothing below has been sent.

## Evidence (static, `~/Code/ripsaw-build/ghidra/out/decomp.c`, in my own words)
- The Windows app picks LED presets by number through the driver's property handler (`0x1f164`). The handler never passes a brightness value from the app: every write to FPGA reg **0x81** is a constant. `OBSERVED`
- Across the driver (`0x1f164`, `0x3d0c8`, `0x3d15c`, `0x3d274`, `0x3d33c`), reg 0x81 only ever gets **0x00, 0x1E (30), 0x46 (70), 0x64 (100)**. The ramp target reg **0x82** only gets 0x00, 0x46, 0x64. `OBSERVED`
- So 0x81 being "brightness 0–100" is `INFERRED`. The evidence: the 0–100 range, 70 used for the red blink and breathe, and 30 used in the alternating preset. That values in between give in-between brightness is `GUESSED` until we test it. The driver has no brightness setting of its own.

## Proposal
**Step 1: test (no new packet types).** Send green steady at 30 % and then at 70 %:
- `01 10 01 80 21`, `01 10 01 81 1E`, `01 10 01 86 11`
- the same with `81 46`

Each of these packets is already allowed (L2 pairs), but the driver never sends this combination (steady green at less than 100). So I'm asking first. You look at the card and say whether it gets dimmer. If not, the slider idea stops here.

**Step 2: rule L3 (only if step 1 shows dimming).**
- Packets: `01 10 01 81 VV` and `01 10 01 82 VV`, with VV from 0x00 to 0x64 (0–100). Nothing above 0x64.
- Slider: "Card LED brightness" 0–100 % in OBS. Every LED preset is sent with its 0x81/0x82 values scaled by the slider (rounded). At 100 % the packets are exactly the driver's. The "off" preset stays at 0.
- `ripsawctl led PRESET --brightness N --send` for testing.

Risk: low. These are the LED PWM registers the driver writes on every start. A wrong value only changes the LED, and a replug restores the power-on red. Values above 100 stay refused.

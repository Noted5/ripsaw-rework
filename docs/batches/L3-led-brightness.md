# Batch L3: LED brightness slider (proposal)

Status: **approved by the user 2026-11-22 ("Approve L3"), implemented.**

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

## Step 1 run (2026-11-22 19:53, approved by the user: "Both: yes")
- `ripsawctl leddim 5 --send` (`captures/transcripts/2026-11-22-195359-l3-leddim.txt`, sha256 a5384331…bc03). Sequence: L2 init, then green steady at 100, 30, 100, 70, 100, 30 %, 5 s each. 31 packets, all OK, 0 refused. The LED was left at green 30 %.
- Read-back before the run: `F1 00 00 03 E8 00 11 03 00 03`. That is the "off" preset the LED helper had sent at 19:53:19, so the helper's writes reached the card. `OBSERVED` (registers)
- **What the LED looked like (user, 2026-11-22):** "Yes, it dimmed". Green at 30 % and 70 % was visibly dimmer than at 100 %. So reg 0x81 is the LED brightness: `OBSERVED` for 30/70/100. Values in between are `INFERRED` to dim proportionally.
- Step 2 approved by the user ("Approve L3").

## Step 2: implementation (2026-11-22)
- Allowlist rule **L3** (`src/core/allowlist.c`): `01 10 01 81 VV` and `01 10 01 82 VV`, VV ≤ 0x64. Driver values still match L2 first and are logged as L2.
- `rs_led_scale` / `rs_led_apply_level` (`src/core/led.c`) scale only 0x81 and 0x82 (rounded); every other write is the driver's. At 100 % the packets are exactly the L2 presets.
- Session `rs_session_set_led_brightness` applies the level within 100 ms while capturing. OBS slider: "Card LED brightness", 0–100 %, default 100. `ripsawctl led PRESET --brightness N --send`.
- Tests:
  - every preset at every level 0–100 passes the allowlist;
  - 0x65–0xFF are refused;
  - in the session tests, 50 % gives 0x81 = 0x32, and a change to 20 % while streaming gives 0x14 (0 refused).
- On the card: `led c2 --brightness 10 --send` (`captures/transcripts/2026-11-22-200054-l3-c2-10.txt`, sha256 aabbdcb2…0edb) sent `81 0A`, 0 refused. The LED was left at green 10 %.

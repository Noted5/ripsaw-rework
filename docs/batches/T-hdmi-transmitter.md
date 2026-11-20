# Batch T: HDMI transmitter (pass-through), discovery

Status: **R9 (read-only probe) proposed, not approved.** No write is proposed yet.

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

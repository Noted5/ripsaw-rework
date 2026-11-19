# Write allowlist

Every transfer the host sends to the Ripsaw must match an entry here, byte for byte. The real USB transport enforces this list in code (`src/core/allowlist.c`): a packet that is not listed is refused before it reaches libusb, and the refusal is logged.

The device has **no vendor control requests** (spec §4.1). "Writes" are therefore **bulk OUT packets on EP 0x01**. Some of them only ask the card to *read* a chip register; they are listed anyway because they are still host-to-device traffic.

Standard requests the OS or libusb issue on their own (GET_DESCRIPTOR, GET_STATUS, GET_CONFIGURATION, and the interface open/claim, which sends no USB request on macOS) are allowed without an entry. SET_CONFIGURATION, SET_INTERFACE, CLEAR_FEATURE(ENDPOINT_HALT) and device reset are **not** used.

Each entry cites its evidence. Adding an entry needs a spec reference, and a reason it cannot touch flash, firmware or the security chip.

## Permanently excluded (spec §0)
Opcodes 0x05, 0x06, 0x07, 0x08, 0x09 (AT88 security chip), 0x0D, 0x15 (flash write), 0x0E, 0x16 (flash read: only with the user's explicit approval, decision 003), any I²C access to address 0xA0, and any opcode not catalogued in spec §4.4.

## Entries

| ID | Bytes (hex) on EP 0x01 | Reply on EP 0x81 | Meaning | Evidence | Risk | Status |
|---|---|---|---|---|---|---|
| P1 | `02 10 01 01 00` | up to 1024-byte buffer; 1 byte expected | I²C write-then-read on bus 0: device 0x20 (FPGA, wire form 0x10), write 1 byte (register 0x00), read 1 byte = FPGA version | spec §4.4 (opcode 0x02 layout, `0x22ffc`), §4.6 (bus path), §9 (`CLFE3::HardwareInit` reads reg 0x00 first, `0x3c858`); FPGA address 0x20 from constructor `0x11c54` | Read of a version register. Opcode 0x02 never writes a chip register. If the bus or address guess is wrong, the I²C transfer NAKs. | **allowed** (2026-11-19) |

## How a read reply is collected
The driver asks for exactly `rlen` bytes. On macOS we submit a 1024-byte buffer (one full packet) so that an unexpectedly long reply arrives as data, not as a babble/overflow error. The actual length is logged. Timeout: 1000 ms. On timeout or stall the tool stops. It does not retry, clear halt or reset.

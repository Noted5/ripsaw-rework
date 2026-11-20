# 008: Audio source mux on PCA9539A P0 pins 0/1, and inferring DevConfig from probes

## Context
After every driver audio step was reproduced (receiver, FPGA, GL730, TX, codec), the GL730's digital inputs still carried exact zeros (G4). The board's DevConfig (flash) was never read (decision 003).

## Options
1. Read DevConfig from flash (decision 003) to learn the board options.
2. Guess at board wiring with experimental writes.
3. Look again at how the driver sets the board's GPIOs, using the disassembly where the decompiler had dropped arguments.

## Choice
Option 3. It found that the constructor and the crossbar handler set P0 pins 0/1 from the audio input pin (HDMI = (1, 0)). My early emulation had that field at 0 and took the component branch. One write (M1, P0 0x72 → 0x71) restored the audio. The DevConfig option bits were inferred from what answers on the bus, so no flash read was needed.

## Reason
Option 3 needs no new risk class and gives the driver's own values. Lesson: when an emulation's default for a device field selects a branch, check which branch the real device takes (registry defaults here) before copying the GPIO values it produces.

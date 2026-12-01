# Third-Party Notices

## bitaxeorg/esp-miner

This firmware uses Bitmain ASIC hardware/protocol details from `bitaxeorg/esp-miner`.
The board registry in `main/m45_board_profile.c` adapts built-in hardware
profiles from ESP-Miner v2.15.4, commit
`d212a0f948cb3ffd90c7ca9572e9b2cf2d865d80`.

- Upstream: [https://github.com/bitaxeorg/esp-miner](https://github.com/bitaxeorg/esp-miner)
- Upstream license: GPL-3.0
- License text: `LICENSES/esp-miner-GPL-3.0.txt`
- Profile source: [`main/device_config.h`](https://github.com/bitaxeorg/ESP-Miner/blob/d212a0f948cb3ffd90c7ca9572e9b2cf2d865d80/main/device_config.h)

Hardware/protocol details used from this upstream project:

- BM1370 chip ID probing, initialization register writes, UART baud commands,
  frequency register programming, nonce-space/hash-counting setup, job packet
  layout, ASIC result decoding, register reads, and version-rolling result
  handling.
- Gamma Duo clock presets, multi-chip BM1370 core-register initialization, and
  addressed hashrate counter reads from ESP-Miner v2.15.4.
- BM1366 and BM1368 initialization sequences, PLL parameters, job and result
  layouts, and stock clock presets. The adaptation is in `main/bm136x.c`.
- BM1397 initialization, PLL programming, midstate job format, result decoding,
  and register telemetry. The adaptation is in `main/bm1397.c` and
  `main/stratum_minimal.c`.
- BM1372/BM1373 discovery aliases, initialization registers, UART speed,
  address encodings, and clock presets from ESP-Miner v2.15.4. The adaptation
  shares the ASIC wire-format implementation in `main/bm136x.c`.
- DS4432U feedback-network constants, regulator-enable and barrel-detect wiring,
  and the core ADC channel. The adaptation is in `main/m45_legacy_power.c`.
  INA260 register units and identity values are from the
  [Texas Instruments INA260 datasheet](https://www.ti.com/lit/ds/symlink/ina260.pdf).
- 12 V TPS546 phase, current, and compensation values, along with EMC2103,
  EMC2302, and TMP1075 board wiring. The adaptations are in
  `main/m45_board_profile.c` and `main/m45_aux_thermal.c`.
  [TPS546D24A datasheet](https://www.ti.com/lit/ds/symlink/tps546d24a.pdf)
  [EMC2103 datasheet](https://ww1.microchip.com/downloads/en/DeviceDoc/20005250.pdf)
  [EMC2302 datasheet](https://ww1.microchip.com/downloads/en/DeviceDoc/EMC2301-2-3-5-Data-Sheet-DS20006532A.pdf)
  [TMP1075 datasheet](https://www.ti.com/lit/ds/symlink/tmp1075.pdf).
- Bitaxe Color I2C and ST7789 wiring and panel orientation from
  `main/device_pins.c` and `main/display.c` in the pinned release.
  [Naja Duo schematic](https://github.com/bitaxeorg/naja-duo/blob/master/BitaxeNajaDuo.kicad_sch)
  [Gamma Hex schematic](https://github.com/bitaxeorg/BitaxeGammaHex/blob/main/BitaxeGammaHex.kicad_sch).

Local firmware behavior, Stratum protocol handling, Bitcoin job construction,
hashing utilities, app state, TPS546 PMBus control, OLED, Wi-Fi, HTTP, and
ASIC safety policy are implemented in this repository's `main/` sources. Local
replacements now provide the Bitaxe I2C helper API, EMC2101 register constants,
BM1370 protocol implementation, BM1370 packet CRC5/CRC16 helpers, BM1370 UART
serial helpers, PLL divider calculation, frequency transition logic, Bitmain
response parsing/chip counting, difficulty mask encoding, and nonce timeout
calculation.

## M45-Core-Firmware

No `M45-Core-Firmware` source files are currently compiled or vendored in this
repository. The local OLED/status code was written in this repo while following
the general shape of that firmware.

## QRCode

The OLED setup view uses a bundled QR code generator in
`main/third_party/qrcode`.

- Upstream: [https://github.com/ricmoo/QRCode](https://github.com/ricmoo/QRCode)
- Additional upstream reference:
  [https://www.nayuki.io/page/qr-code-generator-library](https://www.nayuki.io/page/qr-code-generator-library)
- License: MIT
- License text: `LICENSES/MIT.txt`
- Copyright notices: Richard Moore and Project Nayuki, as preserved in
  `main/third_party/qrcode/qrcode.c` and `main/third_party/qrcode/qrcode.h`.

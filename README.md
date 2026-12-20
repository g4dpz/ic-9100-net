# IC-9100 Ethernet CI-V & Half-Duplex Audio Interface

[![CI](https://github.com/g4dpz/ic-9100-net/actions/workflows/ci.yml/badge.svg)](https://github.com/g4dpz/ic-9100-net/actions/workflows/ci.yml)

Ethernet remote-control and half-duplex audio gateway for the **ICOM IC-9100** built on a **WIZnet W5500-EVB-Pico** (RP2040 + W5500).

## Features
- **Icom Native LAN UDP Server (`wfview` / RS-BA1 compatible):**
  - UDP `50001` Control (handshake, obfuscated login, session tokens, IC-9100 capabilities, ping keepalives, packet retransmission)
  - UDP `50002` CI-V serial tunnel (transparent raw pass-through + live state snooping)
  - UDP `50003` Half-duplex audio stream (16 kHz / 16-bit signed LE PCM mono, plus G.711 µ-law compatibility)
  - Optional TCP `50004` raw CI-V pass-through monitor/bridge
- **Complete IC-9100 CI-V Engine (`src/civ/`):**
  - Full typed command builders, decoders, and live radio state cache covering commands `0x00`–`0x1E` (VFO, Main/Sub, satellite, memories, scanning, duplex/offset, all `0x14` levels, `0x15` meters, `0x16` DSP functions, `0x17` CW keyer, `0x18` power with wake-up preambles, `0x1A` extended settings & `1A 05` set mode, `0x1B` tones/DTCS, `0x1C` PTT/ATU).
  - Single-wire `REMOTE` bus echo stripping, collision detection, and randomized backoff retries.
- **Half-Duplex I2S Audio & Defense-in-Depth TX Safety (`src/audio/`):**
  - Dual-core RP2040 split: **Core 0** handles W5500 SPI+DMA networking, Icom LAN protocol & USB-CDC CLI; **Core 1** handles PIO0 I2S + DMA audio, jitter buffering, clickless 5 ms turnaround ramps, CI-V bus PHY, and the TX safety watchdog.
  - Automatic unkey (CI-V `1C 00 00` + hardware `PTT_OUT` LOW + DAC mute) on TX Time-Out Timer (TOT), network heartbeat loss, Ethernet link down, client disconnect, or MCU watchdog reset.

## Documentation
- [Hardware Wiring Guide](docs/hardware_wiring.md) — W5500-EVB-Pico GPIO map, 3.3 V ↔ 5 V open-collector CI-V interface, 13-pin `ACC` audio isolation, and I2S codec wiring (`PCM1808+PCM5102A` or `WM8960`).
- [IC-9100 Menu Setup](docs/ic9100_menu_setup.md) — Required IC-9100 menu items and `wfview` connection defaults.

## Building & Testing

### 1. Host Unit Tests & Live Localhost Simulator (macOS / Linux)
```bash
cmake -B build-host -G Ninja -DIC9100_HOST_BUILD=ON
cmake --build build-host
ctest --test-dir build-host --output-on-failure -V
```

Run the live localhost simulator (connect `wfview` to `127.0.0.1`, user `admin`, pass `ic9100net`):
```bash
./build-host/ic9100_udp_sim
```

### 2. RP2040 Firmware (W5500-EVB-Pico)
Requires `PICO_SDK_PATH` and an `arm-none-eabi-gcc` toolchain with newlib (e.g., official Arm GNU Toolchain):
```bash
cmake -B build-pico -G Ninja \
  -DPICO_TOOLCHAIN_PATH=/Applications/ArmGNUToolchain/14.3.rel1/arm-none-eabi/bin \
  -DIC9100_AUDIO_CODEC=GENERIC_I2S
cmake --build build-pico
```
For a `WM8960` I2C codec instead of `PCM1808 + PCM5102A`, pass `-DIC9100_AUDIO_CODEC=WM8960`.

Flash `build-pico/ic9100_net.uf2` by holding **BOOTSEL** on the W5500-EVB-Pico while connecting USB and copying the `.uf2` file to the `RPI-RP2` drive. Connect a terminal (115200 baud) to the USB-CDC serial port and type `help` to configure IP/DHCP, credentials, CI-V address/baud, audio gains, and TOT limits.

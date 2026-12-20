# Copilot Instructions — `ic-9100-net`

This repository implements an **Ethernet CI-V remote-control and half-duplex audio interface** for the **ICOM IC-9100** transceiver targeting a **WIZnet W5500-EVB-Pico** (RP2040 + onboard W5500).

## Architecture Overview

- **Hardware-independent core library (`ic9100_core`):**
  - `src/civ/`: CI-V wire framing (`civ_frame.*`), single-wire half-duplex bus PHY with echo stripping & collision backoff (`civ_bus.*`), and full typed IC-9100 command encoders/decoders + live snooped state cache (`ic9100_civ.*`, default radio address `0x7C`).
  - `src/icom_lan/`: Icom Native LAN UDP server (`wfview` / RS-BA1 compatible: UDP `50001` Control, `50002` CI-V tunnel, `50003` Audio) with 95-byte S-box credential obfuscation, bounded retransmit buffers, and PCM16 / G.711 µ-law audio support.
  - `src/audio/half_duplex_audio.*`: 20 ms mono audio framing (16 kHz / 16-bit PCM = 320 samples / 640 bytes), configurable TX jitter buffer, 5 ms clickless turnaround ramps, and multi-layer TX safety watchdog (`tx_watchdog_t`).
  - `src/cli/usb_cli.*` & `src/config/app_config.*`: Diagnostics/configuration CLI and CRC32-validated flash configuration.
  - `src/common/`: Lock-free C11 atomic SPSC ring buffer (`spsc_ring.h`) and IEEE 802.3 CRC32 (`crc32.*`).
- **RP2040-specific layer (excluded from `-DIC9100_HOST_BUILD=ON`):**
  - `src/main.c`: Dual-core bootstrap. **Core 0** exclusively owns W5500 SPI0+DMA networking, Icom LAN UDP protocol, optional TCP `50004` raw CI-V bridge, and USB-CDC CLI. **Core 1** exclusively owns PIO0 I2S + DMA audio, UART0 CI-V bus timing, hardware PTT (`GP11`), and the TX safety watchdog.
  - `src/net/w5500_port.*`: WIZnet `ioLibrary_Driver` SPI0 + DMA burst callbacks, DHCP with static IP fallback, and PHY link monitoring.
  - `src/audio/i2s_rp2040.pio`, `i2s_rp2040.*`, `audio_codec_hal.*`: 16-bit stereo Philips I2S master PIO (exact 4 cycles/BCLK, 128 cycles/sample) and swappable codec HAL (`GENERIC_I2S` for `PCM1808+PCM5102A`, `WM8960` via I2C1).
  - `src/civ/civ_uart_rp2040.*`: UART0 (`GP0`/`GP1`) CI-V transport.

## Hard Hardware & Safety Invariants (DO NOT BREAK)

1. **Reserved W5500 Pins (`GP16`–`GP21`):** On W5500-EVB-Pico, `GP16` (MISO), `GP17` (CSn), `GP18` (SCK), `GP19` (MOSI), `GP20` (RSTn), and `GP21` (INTn) are hardwired to the onboard W5500. Never reassign them.
2. **Consecutive PIO I2S Side-Set Pins:** `I2S_PIN_BCLK` (`GP7`) and `I2S_PIN_LRCLK` (`GP8`) **must** remain consecutive GPIOs for PIO 2-bit side-set.
3. **W5500 Socket Buffer Budget:** Total W5500 hardware RAM is strictly **16 KB TX + 16 KB RX** across 8 sockets (currently `{2, 2, 8, 2, 2, 0, 0, 0}`). Every socket size must be a power of 2 and the sum must never exceed 16 KB.
4. **Core Ownership:** Never call W5500 `ioLibrary_Driver` functions from Core 1. All Core 0 ↔ Core 1 communication must go through `spsc_ring_t` or `<stdatomic.h>` flags. Before writing flash (`app_config_save`), always unkey PTT and pause Core 1 with `multicore_lockout_start_blocking()`.
5. **Fail-Safe TX / PTT Safety:**
   - `RADIO_PIN_PTT_OUT` (`GP11`) must be driven LOW immediately at boot and on any reset/error.
   - Never bypass `tx_watchdog_t`. Any Ethernet link-down, session disconnect, heartbeat timeout, or TX Time-Out Timer (TOT) expiry must immediately unkey both hardware PTT (`GP11` LOW) and CI-V (`1C 00 00`) and mute DAC output.
6. **ARM Cortex-M0+ Alignment:** Never cast raw network byte buffers directly to multi-byte structs. Always use `icom_rd_*` / `icom_wr_*` byte-order helpers in `src/icom_lan/icom_lan_proto.h`.
7. **Keep Core Code Portable:** Do not include Pico SDK headers in `src/civ/` (except `civ_uart_rp2040.*`), `src/icom_lan/`, `src/audio/half_duplex_audio.*`, `src/cli/`, or `src/common/`. All protocol and state-machine changes must be covered by host unit tests in `tests/unit/`.

## Build & Test Commands

### Host Unit Tests & Localhost Simulator (always run after changes)
```bash
cmake -B build-host -G Ninja -DIC9100_HOST_BUILD=ON
cmake --build build-host
ctest --test-dir build-host --output-on-failure -V
```

### RP2040 Firmware Cross-Compilation
```bash
cmake -B build-pico -G Ninja -DIC9100_AUDIO_CODEC=GENERIC_I2S
cmake --build build-pico
```
Also verify `-DIC9100_AUDIO_CODEC=WM8960` when modifying audio/codec code.

## Coding Conventions
- ISO C11 (`-Wall -Wextra -Wpedantic`), zero warnings permitted in project sources.
- Never modify files inside `third_party/ioLibrary_Driver/` (configured externally via `-D_WIZCHIP_=5500`).
- Maintain both transparent raw CI-V pass-through and typed IC-9100 command APIs when extending CI-V features.

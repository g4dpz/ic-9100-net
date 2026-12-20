# Hardware Wiring Guide — IC-9100 Ethernet Interface (W5500-EVB-Pico)

## 1. WIZnet W5500-EVB-Pico Pin Allocation

### Onboard Hardwired Pins (Reserved — Do Not Connect Externally)
| GPIO | Signal | Function |
| :--- | :--- | :--- |
| GP16 | `SPI0_RX` (MISO) | W5500 MISO |
| GP17 | `SPI0_CSn` | W5500 Chip Select (Active Low) |
| GP18 | `SPI0_SCK` | W5500 SPI Clock |
| GP19 | `SPI0_TX` (MOSI) | W5500 MOSI |
| GP20 | `W5500_RSTn` | W5500 Hardware Reset (Active Low) |
| GP21 | `W5500_INTn` | W5500 Interrupt (Active Low) |

### External Peripheral Pins
| GPIO | Signal | Direction | Connection |
| :--- | :--- | :--- | :--- |
| GP0 | `CIV_TX` | Out (UART0 TX) | CI-V open-collector driver input |
| GP1 | `CIV_RX` | In (UART0 RX) | CI-V bus receiver (3.3 V clamped) |
| GP2 | `CODEC_SDA` | Bi-dir (I2C1) | Optional I2C codec control (e.g., WM8960) |
| GP3 | `CODEC_SCL` | Out (I2C1) | Optional I2C codec control |
| GP6 | `I2S_MCLK` | Out (PIO/PWM) | 256×Fs master clock (4.096 MHz @ 16 kHz) |
| GP7 | `I2S_BCLK` | Out (PIO0 SS0) | I2S bit clock (512 kHz @ 16 kHz × 16-bit × 2ch) |
| GP8 | `I2S_LRCLK` | Out (PIO0 SS1) | I2S word select / LRCK (16 kHz) |
| GP9 | `I2S_DOUT` | Out (PIO0) | TX audio RP2040 → DAC → `ACC` Pin 4 (`MOD`) |
| GP10 | `I2S_DIN` | In (PIO0) | RX audio `ACC` Pin 1 (`AF OUT`) → ADC → RP2040 |
| GP11 | `PTT_OUT` | Out (GPIO) | Fail-safe pull-down → open-collector → `ACC` Pin 10 (`PTT`) |
| GP12 | `SQL_IN` | In (GPIO) | Optional squelch sense ← `ACC` Pin 6 (`SQL`) |
| GP13 | `SEND_IN` | In (GPIO) | Optional TX feedback ← `ACC` Pin 3 (`SEND`) |
| GP25 | `STATUS_LED` | Out (GPIO) | Onboard status LED |

---

## 2. CI-V Single-Wire 3.3 V ↔ 5 V Interface (`REMOTE` 3.5 mm Mono Jack)

The IC-9100 `REMOTE` jack is a **single-wire open-collector 5 V TTL** half-duplex bus (idle = ~5 V pulled up inside the radio; mark/start = 0 V). RP2040 GPIOs are **NOT 5 V tolerant**, so direct connection will damage the RP2040.

### Recommended Open-Collector Circuit (2× BSS138 or 2N7000 + Schottky / 74LVC1G07)

```text
                       +3.3V (Pico)
                         │
                        10kΩ
                         │
  GP0 (UART0_TX) ────────┴──► Gate of Q1 (2N7000 / BSS138)
                              (or invert via NPN 2N3904)
```

Because UART TX idles **HIGH** (3.3 V) and asserts **LOW** (0 V) for start/0 bits, use a **non-inverting open-drain buffer** (`74LVC1G07` powered at 3.3 V, 5 V-tolerant open-drain output) OR a simple diode + resistor clamp:

```text
  Option A (Cleanest — 1 IC: 74LVC1G07 + 1N5819 + 10k/20k divider):

  GP0 (UART0_TX) ──► [ 74LVC1G07 (OD) ] ──┬──► IC-9100 REMOTE Tip (CI-V)
                                          │
                                         10kΩ
                                          ├──► GP1 (UART0_RX)
                                         18kΩ
                                          │
                                         GND ──► IC-9100 REMOTE Sleeve (GND)
```

- When `GP0` is HIGH (idle), `74LVC1G07` output is High-Z, letting the IC-9100 pull the bus to 5 V.
- When `GP0` goes LOW, `74LVC1G07` pulls the CI-V bus cleanly to GND.
- The 10 kΩ / 18 kΩ divider scales the 5 V bus to ~3.2 V at `GP1` (safe for RP2040).
- Every byte sent on `GP0` echoes back on `GP1`; the firmware strips exact echoes and detects collisions automatically.

---

## 3. IC-9100 13-Pin DIN `ACC` Audio & PTT Interface

| ACC Pin | Signal | Direction | Interface Connection |
| :---: | :--- | :--- | :--- |
| **1** | `AF OUT` | Radio → Pico | Fixed-level RX audio → 1:1 600 Ω isolation transformer → I2S ADC Left IN |
| **2** | `GND` | Common | Audio transformer radio-side ground & PTT ground |
| **3** | `SEND` | Radio → Pico | Active-low during TX (optional open-collector sense to `GP13` via 10k/18k divider) |
| **4** | `MOD` | Pico → Radio | I2S DAC Left OUT → 10 kΩ trim pot / 10:1 attenuator → 1:1 600 Ω transformer → `MOD` |
| **10** | `PTT` | Pico → Radio | Active-low TX key ← Drain of N-MOSFET (`2N7000` / `BSS138`), Gate ← `GP11` (with 100 kΩ pull-down to GND!) |

> **Critical Safety Note on `GP11` (`PTT_OUT`):** Always include an external **100 kΩ pull-down resistor** from `GP11` (MOSFET gate) to GND so the radio is guaranteed to stay in **RX** during power-up, bootloader mode, or MCU reset.

---

## 4. Recommended External I2S Codec Modules

Both options are supported via the `audio_codec_hal.h` abstraction:

### Option 1 (Simplest / Recommended Default): `PCM1808` ADC + `PCM5102A` DAC
- Zero I2C configuration required; hardware-strapped for 16/24-bit standard I2S slave mode.
- **PCM1808 (ADC):** `SCKI` ← `GP6` (MCLK 4.096 MHz), `BCK` ← `GP7`, `LRCK` ← `GP8`, `DOUT` → `GP10` (`I2S_DIN`), `FMT=LOW` (I2S), `MD0=LOW, MD1=LOW` (slave).
- **PCM5102A (DAC):** `BCK` ← `GP7`, `LCK` ← `GP8`, `DIN` ← `GP9` (`I2S_DOUT`), `SCK` tied to GND (internal PLL) or `GP6`, `FMT=LOW` (I2S), `XSMT=3.3V`.

### Option 2 (Single-Board All-in-One): `WM8960` Stereo Codec Breakout
- Single module providing both ADC and DAC with programmable analog PGA gain over I2C1 (`GP2`/`GP3`, address `0x1A`).
- Select at CMake configure time with `-DIC9100_AUDIO_CODEC=WM8960` (default: `GENERIC_I2S` for PCM1808+PCM5102A).

---

## 5. RF Immunity & Grounding Best Practices
- Use **two 1:1 600 Ω audio isolation transformers** (e.g., Bourns LM-NP-1001-B1) on `AF OUT` and `MOD` to break ground loops between the IC-9100 chassis and Ethernet/power supply ground.
- Add 100 nF + 1 nF ceramic decoupling capacitors and snap-on Type-31 ferrite chokes on the `REMOTE`, `ACC`, and Ethernet cables near the enclosure to prevent RF feedback during HF/VHF/UHF transmission.

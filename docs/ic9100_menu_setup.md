# ICOM IC-9100 Menu Configuration Checklist

Configure the following settings in the IC-9100 **SET** menu before connecting the Ethernet interface.

## 1. CI-V Settings
| Menu Item | Setting | Recommended Value | Notes |
| :---: | :--- | :--- | :--- |
| **60** | `CI-V Baud Rate` | **`19200`** | Avoid `Auto`; fixed 19,200 bps ensures fast, deterministic framing and meter polling. |
| **61** | `CI-V Address` | **`7Ch`** | Default IC-9100 address (must match `civ_addr` in RP2040 config). |
| **62** | `CI-V Transceive` | **`ON`** (or `OFF`) | `ON` allows live front-panel knob changes to propagate to `wfview`; firmware handles unsolicited frames cleanly. |
| **63** | `CI-V Output (for ANT)` | `OFF` | Leave `OFF` unless sharing bus with an auto-tuner/band decoder. |

## 2. Audio & Modulation Routing (`ACC` Socket)
| Menu Item | Setting | Recommended Value | Notes |
| :---: | :--- | :--- | :--- |
| **52** | `ACC MOD Level` | **`50%`** (adjust via ALC) | Adjust while transmitting a 1 kHz tone into a dummy load so ALC stays just inside the bottom third of the ALC zone. |
| **54** | `DATA OFF MOD` | **`MIC,ACC`** (or `ACC`) | Allows TX modulation from the `ACC` Pin 4 (`MOD`) input in normal voice modes (SSB/FM/AM) when keyed via CI-V or `ACC PTT`. |
| **55** | `DATA MOD` | **`ACC`** | Routes TX audio from `ACC` Pin 4 (`MOD`) when DATA mode (`SSB-D` / `FM-D`) is enabled (ideal for FT8/PSK/RTTY). |

## 3. Client Software (`wfview` / RS-BA1) Defaults
- **Control Port:** `50001` (UDP)
- **CI-V Serial Port:** `50002` (UDP)
- **Audio Port:** `50003` (UDP)
- **Default Username / Password:** `admin` / `ic9100net` (configurable via USB-CDC CLI and stored in RP2040 flash)
- **Audio Codec:** 16-bit signed LE PCM, 16 kHz, Mono (half-duplex)
- **CI-V Address:** `0x7C` (IC-9100)

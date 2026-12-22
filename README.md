# Five Nights at Freddy's 1 on ESP32-S3

A playable C port of **Five Nights at Freddy's 1** running natively on an **ESP32-S3 N16R8** (16 MB Flash, 8 MB Octal PSRAM) with a 1.8" 160x128 ST7735S SPI TFT display and direct PWM audio output. No SD card and no I2S DAC needed.

No copyrighted sprites, audio, or game files are included in this repo. Instead, a Python script (`tools/pack_assets.py`) extracts the images and sounds locally from your own legally owned PC copy of `FiveNightsatFreddys.exe` (tested with PC v1.132, 605 images / 52 sounds) and packs them into a single flash image (`build/assets.bin`).

---

## Gameplay & Photos

**Full demo with audio** (recorded straight from the salvaged speaker):

https://github.com/user-attachments/assets/7e3f2586-7a6f-47dd-b8d7-9f4e0f6486fa

<table>
  <tr>
    <td align="center" width="51%">
      <img src="docs/media/demo_gameplay.webp" alt="FNaF 1 title screen, office, cameras, nose honk, and Foxy CAM 2A sprint on ESP32-S3" width="100%" /><br/>
      <sub>Title screen, office doors &amp; lights, cameras, nose <code>HONK!</code>, and Foxy <code>CAM 2A</code> sprint &amp; jumpscare</sub>
    </td>
    <td align="center" width="49%">
      <img src="docs/media/demo_highlights.webp" alt="Power Out Freddy, Custom Night 1/9/8/7 Golden Freddy, 5 to 6 AM confetti, and Pink Slip on ESP32-S3" width="100%" /><br/>
      <sub>Power Out Freddy, Custom Night <code>1/9/8/7</code> Golden Freddy, <code>5 → 6 AM</code> confetti &amp; Pink Slip</sub>
    </td>
  </tr>
</table>

| Title Screen (2 Stars + Unlocks) | Office (`160×128` Panoramic Pan) | Cameras (`CAM 1A` Show Stage) |
|---|---|---|
| ![Title Screen](docs/media/title_screen.jpg) | ![Office View](docs/media/office_view.jpg) | ![CAM 1A Show Stage](docs/media/camera_1a.jpg) |

---

## What's Included

- **Full game flow:** Boot warning (including the 1-in-100 eyeless Bonnie boot flash), animated title screen with Freddy twitches and TV static, *Help Wanted* newspaper, 12:00 AM night intro screens, Nights 1-5, unlockable 6th Night, Custom Night (0-20 AI + `1/9/8/7` easter egg), 3 completion stars saved to NVS flash, rolling 5 -> 6 AM screen, and all three endings (Paycheck, Overtime, Pink Slip).
- **Office & all 11 cameras:** Panoramic 240x128 office with automatic panning toward the last door/light you used, animated steel doors, flickering hallway lights, spinning desk fan, Freddy nose honk, camera panning with 2 s edge holds, 3 s signal loss on movement, Foxy's 6-frame CAM 2A sprint, audio-only Kitchen (CAM 6), hallucinations, and room easter eggs.
- **Original audio:** 24 short SFX loaded in PSRAM plus 11 long tracks streamed directly from Flash (all 5 full uncut Phone Guy calls, full 62 s title music, full 61 s Toreador March, ambience, eerie tension track, Pirate Song, and Circus).
- **Two control options:** Works with 5 simple tactile push buttons or an auto-detected M5Stack CardKB over I2C (or both at once).
- **Small intentional tweaks vs PC:** Falling confetti was added on top of the 6 AM lock-in, and Golden Freddy's jumpscare transitions to Game Over instead of crashing/rebooting the ESP32.

---

## Parts List

- **ESP32-S3 N16R8** dev board (16 MB QIO Flash + 8 MB Octal PSRAM)
- **1.8" ST7735S SPI TFT** display (160x128, 3.3 V)
- **Small analog mono amplifier** (e.g. 8002B, PAM8403, or LM386) + **8 Ohm speaker**
- **15 kOhm resistor** (10 kOhm-22 kOhm works) + **100 nF ceramic capacitor** (104, non-polarized)
- **Controls:** M5Stack CardKB (I2C) and/or 5 tactile push buttons

### Build Note (Salvaged Hardware Edition)
I built this on a student budget, so instead of waiting for an I2S DAC module I raided whatever dead electronics were lying around:
- **Amplifier:** an `8002B` 3 W mono amp salvaged from an old car Bluetooth handsfree speaker (`ZYB-BYL02`). Since the ESP32-S3 only has BLE (no Classic Bluetooth A2DP), I desoldered three tiny SMD parts with a regular soldering iron (no hot-air station, just patience) to isolate the old BT chip, bridged Pin 1 (`SHDN`) to `GND` with a copper wire to keep the amp permanently enabled, and fed `GPIO 6` into the input through a `15 kOhm` resistor and a `100 nF` (`104`) ceramic cap.
- **Speaker:** pulled out of a broken **Samsung Galaxy Tab S6 Lite** (~7.3 Ohm).
- **Why LEDC PWM instead of I2S PDM:** I tried ESP32-S3's built-in `I2S PDM TX` first, which produced loud sigma-delta idle-tone crackling even while muted (unplugging `GPIO 6` went dead silent, proving the amp board itself was clean). Switching to a 78.125 kHz 10-bit LEDC PWM carrier updated at 32 kHz with 1st-order error-diffusion dithering solved it completely: at silence it holds an exact 50% duty cycle (`512/1024`) and stays dead quiet.

| Complete Breadboard Build (ESP32-S3, ST7735S, CardKB, `8002B` Amp &amp; Tab S6 Lite Speaker) | Close-up: Copper `SHDN` Jumper, `104` Cap &amp; `15 kOhm` Resistor |
|---|---|
| ![Salvaged Hardware Setup](docs/media/hardware_setup.jpg) | ![Salvaged 8002B Amp Close-up](docs/media/salvaged_amp.jpg) |

---

## Wiring

All pins stay clear of ESP32-S3 Flash/PSRAM (`GPIO 26-37`), strapping pins (`0, 3, 45, 46`), USB (`19, 20`), and UART0 (`43, 44`).

### ST7735S Display (SPI2 @ 26 MHz, 3.3 V)
| Display Pin | ESP32-S3 GPIO |
|---|---|
| VCC | 3V3 |
| GND | GND |
| SCK / SCL | GPIO 12 |
| SDA / MOSI | GPIO 11 |
| CS | GPIO 10 |
| DC / A0 | GPIO 9 |
| RST / RES | GPIO 8 |
| BL / BLK | GPIO 7 *(or 3V3)* |

### PWM Audio Output (GPIO 6 -> Analog Amp)
Feed `GPIO 6` through a series resistor and DC-blocking capacitor straight into the audio input of an analog amp powered from `3V3` and `GND`:
```text
ESP32 GPIO 6 ──[ 15 kOhm ]──( 100 nF / 104 )──> Amp Audio IN
```
If you use long jumper wires and hear high-frequency hiss, add a `1 kOhm-4.7 kOhm` + `10 nF` RC low-pass filter to `GND` before the `15 kOhm` resistor. (`GPIO 1, 2` and `39-42` are left free if you ever want to wire an I2S DAC or microSD reader.)

### Input Option A: M5Stack CardKB (I2C0 @ `0x5F`, auto-detected at boot)
| CardKB (Grove) | ESP32-S3 |
|---|---|
| GND (Black) | GND |
| 5V (Red) | 5V |
| SDA (Yellow) | GPIO 4 |
| SCL (White) | GPIO 5 |

### Input Option B: 5 Push Buttons (active-LOW, internal pull-up -> button to GND)
| Button | ESP32-S3 GPIO |
|---|---|
| Left Door (`L_DOOR`) | GPIO 13 |
| Left Light (`L_LIGHT`) | GPIO 14 |
| Camera Monitor (`MONITOR`) | GPIO 15 |
| Right Light (`R_LIGHT`) | GPIO 16 |
| Right Door (`R_DOOR`) | GPIO 17 |

---

## Controls

| Screen | 5 Buttons | M5Stack CardKB |
|---|---|---|
| **Title Menu** | `L_LIGHT` / `R_LIGHT`: Move cursor<br>`L_DOOR` / `R_DOOR`: Select unlocked night<br>`MONITOR`: Confirm | `Q`/`W` or `E`/`R`: Move cursor<br>`A`/`D` or `←`/`→`: Select unlocked night<br>`Space` / `Enter`: Confirm<br>`N` / `H` / `B`: Freddy nose honk |
| **Custom Night** | `L_DOOR` / `R_DOOR`: Select slot / `READY`<br>`L_LIGHT` / `R_LIGHT`: AI `-` / `+`<br>`MONITOR`: Jump to `READY` / Start<br>`L_LIGHT + R_LIGHT`: Back | `A`/`D` or `←`/`→`: Select slot / `READY`<br>`Q`/`W` or `E`/`R`: AI `-` / `+`<br>`Space` / `Enter`: Jump to `READY` / Start<br>`K` / `C` / `Esc` / `Backspace`: Back |
| **Office** | `L_DOOR` / `R_DOOR`: Toggle doors<br>`L_LIGHT` / `R_LIGHT`: Toggle lights<br>`L_LIGHT + R_LIGHT`: Mute Phone Guy<br>`MONITOR`: Open cameras | `A`/`←` / `D`/`→`: Toggle doors<br>`Q`/`W` / `E`/`R`: Toggle lights<br>`Space` / `Enter`: Open cameras<br>`N` / `H` / `B`: Freddy nose honk<br>`K` / `C` / `Esc` / `Backspace`: Mute Phone Guy |
| **Cameras** | `L_LIGHT` / `R_LIGHT`: Prev / Next cam<br>`L_DOOR` / `R_DOOR`: Quick-jump `1C` / `4B`<br>`MONITOR`: Close cameras | `Q`/`W` / `E`/`R`: Prev / Next cam<br>`A` / `D`: Quick-jump `1C` / `4B`<br>`1`-`9`, `0`, `-`: Direct cam `1A`-`7`<br>`Space` / `Enter`: Close cameras |
| **Volume** | - | `↑` / `X` / `.` / `+` / `=`: Volume up (+10%)<br>`↓` / `Z` / `,`: Volume down (-10%)<br>`M`: Mute / Unmute |

---

## Quick Start (Pre-built Binary, No ESP-IDF Needed)

Requires **Python 3.8+**. Install Pillow and `esptool` once:
```bash
pip install pillow esptool
```

1. **Flash the firmware** from the GitHub **Releases** page (`fnaf1_esp32s3_firmware_merged.bin`) to address `0x0` (replace `COM3` with your port, e.g. `/dev/ttyUSB0` or `/dev/cu.usbserial-*`):
   ```bash
   esptool --chip esp32s3 -p COM3 -b 460800 --before default_reset --after hard_reset write_flash --flash_mode dio --flash_freq 80m --flash_size 16MB 0x0 fnaf1_esp32s3_firmware_merged.bin
   ```
   *(Or use Espressif Flash Download Tool / [ESP Tool JS](https://espressif.github.io/esptool-js/) at offset `0x0`. If you boot the board before step 3, it still runs in a basic text/silhouette fallback mode so you can verify your wiring.)*
2. **Pack your own game assets** (tested on PC FNaF 1 v1.132):
   - On Windows, double-click `tools\pack_assets.bat` (opens a file picker for `FiveNightsatFreddys.exe`) or drag-and-drop `FiveNightsatFreddys.exe` onto `pack_assets.bat`.
   - On Linux/macOS/CLI:
     ```bash
     python3 tools/pack_assets.py /path/to/FiveNightsatFreddys.exe
     ```
3. **Flash `build/assets.bin` to `0x210000`**:
   ```bash
   esptool --chip esp32s3 -p COM3 -b 460800 write_flash 0x210000 build/assets.bin
   ```

---

## Building from Source (ESP-IDF v5.4.2)

```powershell
# 1. Build and flash firmware (replace COM3 with your port)
powershell -NoProfile -ExecutionPolicy Bypass -File tools\idf.ps1 build
powershell -NoProfile -ExecutionPolicy Bypass -File tools\idf.ps1 -p COM3 -b 460800 flash

# 2. Extract and pack the 178 assets from FiveNightsatFreddys.exe
#    (use `py -3` on Windows or `python3` on Linux/macOS)
py -3 tools/pack_assets.py "C:\Path\To\FiveNightsatFreddys.exe"

# 3. Flash assets.bin to the 0x210000 partition
powershell -NoProfile -ExecutionPolicy Bypass -File tools\flash_assets.ps1 -Port COM3
```
On **Linux/macOS** (inside an active ESP-IDF shell), use `idf.py` directly:
```bash
idf.py build && idf.py -p /dev/ttyUSB0 -b 460800 flash
python3 tools/pack_assets.py /path/to/FiveNightsatFreddys.exe
esptool.py --chip esp32s3 -p /dev/ttyUSB0 -b 460800 write_flash 0x210000 build/assets.bin
```
Note: `idf.py fullclean` wipes the `build/` folder (including `build/assets.bin`), so pass `--out assets.bin` if you want to keep your packed assets outside `build/`. To merge bootloader, partition table, and app into one `.bin` for flashing at `0x0`, run `tools\make_release_bin.ps1`.

### Troubleshooting (ST7735S Displays & Flash)
- **Inverted or swapped colors (red/blue) / 1-2 px border offset:** Cheap ST7735S modules come in slightly different panel revisions. In `main/hw_config.h`, try `LCD_INVERT 1` (for negative colors), `LCD_MADCTL 0xA8` (for BGR panels), or `LCD_X_OFFSET 1` / `LCD_Y_OFFSET 2`, then rebuild.
- **Wrong board or `.exe` version:** You need an **N16R8** (16 MB Flash, 8 MB Octal PSRAM); 2 MB PSRAM or 8 MB Flash boards cannot hold the 6.46 MB PSRAM asset pack / 10.06 MB flash partition. `pack_assets.py` expects PC FNaF 1 **v1.132** (605 images / 52 sounds) and will exit with an error if the bank layout does not match.

### Modding & Build Flags
- **Custom sprites or sounds (`--override-dir`):** Drop PNG/JPG/BMP images (`FAN_0.png`, `OFFICE_DARK.png`, `CAM1C_STAGE0.png`, etc.) or WAV files (`SND_NOSE_HONK.wav`, `SND_TITLE_MUSIC.wav`, `PHONE_NIGHT1.wav`, etc.) matching any asset name in `tools/pack_assets.py` into a folder and run:
  ```powershell
  py -3 tools/pack_assets.py "FiveNightsatFreddys.exe" --override-dir custom_assets
  ```
- **Compile-time flags:** `-DFNAF_DEMO_NIGHT_SELECT` lets you cycle Nights 1-5 freely on the Title screen (by default `Continue` only cycles nights you have unlocked), and `-DFNAF_SHOW_FPS` enables a bottom-right FPS readout.
- **Pinout / display tweaks:** Edit `main/hw_config.h` (`LCD_MADCTL`, `LCD_INVERT`, `LCD_X_OFFSET`, `LCD_Y_OFFSET`, GPIOs).

---

## Technical Details (ESP32-S3 & FNaF 1 v1.132 Internals)

### Architecture & Memory Footprint
```text
+------------------------------------------------------------------------+
| ESP32-S3 N16R8 (240 MHz Dual-Core, 16 MB QIO Flash, 8 MB Octal PSRAM)  |
+-----------------------------------+------------------------------------+
| Core 0:                           | Core 1:                            |
| - logic_task (100 Hz AI & input)  | - render_task (30 FPS SPI2 DMA)    |
| - audio_task (6ch PCM16 mixer +   | - Reads atomic RenderSnapshot      |
|   2 Flash IMA-ADPCM4 streams)     | - Blits PSRAM -> internal DMA FB   |
| - 32 kHz GPTimer ISR -> 78 kHz PWM| - Split 2x20 KB DMA @ 26 MHz       |
+-----------------------------------+------------------------------------+

16 MB Flash Partition Table (partitions.csv)
  0x009000  nvs       (24 KB)     Saved night, stars (0-3), unlocks, Custom AI
  0x00F000  phy_init  (4 KB)
  0x010000  factory   (2 MB)      App binary: 334 KB (84% free, -O2)
  0x210000  assets    (13.94 MB)  FNF1 pack: 10.06 MB (3.88 MB free)
```

- **Octal PSRAM (8 MB @ 80 MHz):** 6.46 MB used for 167 preloaded assets (143 RGB565_BE / GRAY8 / colorkey sprites + 24 16 kHz PCM16 SFX), **1.52 MB free**.
- **Internal SRAM:** ~266 KB free after boot. Two 160x128 RGB565_BE framebuffers (`2 x 40,960 B`, 32-byte aligned) live in internal DMA SRAM.
- **Split SPI DMA (`main/lcd.c`):** Each frame is queued as two `20,480 B` `spi_device_queue_trans` transfers at 26 MHz to stay under the ESP32-S3 32 KB hardware SPI DMA transfer limit (`SPI_LL_DMA_MAX_BIT_LEN`) without blocking Core 1. Core 0 and Core 1 share only a spinlock-copied `RenderSnapshot` (~100 B).
- **PWM Audio Engine (`main/audio.c`):** Uses a 78.125 kHz 10-bit LEDC carrier (`80 MHz APB / 1024`, `GPIO_DRIVE_CAP_0`) updated at 32 kHz from an `IRAM_ATTR` `GPTimer` ISR reading a lock-free 2048-sample DRAM ring buffer (with 2x linear interpolation and 1st-order error-diffusion dithering). The mixer runs 2 loop channels + 4 one-shot channels (UI blips will not steal channels from gameplay cues like Foxy's run or Freddy's laugh) plus 2 `static` Flash IMA-ADPCM4 decoders (0 B PSRAM, dedicated Phone Guy stream with soft-limiter + ducking, and a shared ambient/music stream where Kitchen Toreador March takes priority over one-shots).
- **Low-RAM BYOC Packer (`tools/fnaf_exe_reader.py`, `tools/pack_assets.py`):** Scans the Clickteam Fusion 2.5 `0x6666`/`0x6668` bank offsets in a single `mmap` pass and decodes only the 147 image handles and 35 sound handles actually used. Freddy's distant camera frames (`CAM 1B`, `4A`, `4B`, `7`) use a custom peak-preserving downscaler (`resize_preserve_eyes`) so his 2x2 px glowing pinpoint eyes survive 1600x720 -> 200x128 scaling on a 1.8" LCD.

### FNaF 1 PC v1.132 Mechanics (`main/fnaf_engine.c`)
- **Night clock:** 90 s for 12 AM + 5 x 89 s for 1-5 AM (535 s total). Keeps running during Power Out, so hitting 6 AM during Toreador March still wins the night.
- **Power:** Integer `999` pool (displays `floor(power_raw / 10)%`), drains `-usage` (1..4) every 1 s, passive night drain `-1` every 6/5/4/3 s on Nights 2/3/4/5+, and Foxy closed-door drain `10 + 50 * bang_count` (1%, 6%, 11%, ...).
- **AI & Timers:** Exact starting AI for Nights 1-6 (including Night 4 Freddy 1-or-2 RNG) and hourly bumps (2 AM Bonnie +1; 3 AM & 4 AM Bonnie/Chica/Foxy +1).
  - **Bonnie (4.97 s) & Chica (4.98 s):** Exact 50/50 transition graphs, retreat to `1B` / `4A` when blocked, enter office & jam door/light when open, instant jumpscare on monitor drop or forced drop at 30 s if monitor stays open (keeping monitor down does not trigger them).
  - **Freddy (3.02 s):** Fixed path `1A -> 1B -> 7 -> 6 -> 4A -> 4B -> Office`, cannot leave 1A until Bonnie and Chica leave, 2-stage `max(0, 1000 - 100 * AI)` frame delay @ 60 FPS reset while watching his camera, `3.02 s` opportunity blocked while monitor is open, CAM 4B 4/20 stall/retreat rule (only moves from 4B when monitor is up on another camera: retreats to 4A if right door is closed, enters office if open), 1-in-4 per second office attack while monitor is down, and Toreador March while in CAM 6.
  - **Foxy (5.01 s):** Blocked while viewing any camera; closing monitor sets a `50 + Random(1000)` frame lockout (0.83-17.48 s) that ticks down only while the monitor is down; Stage 3 starts a 25 s strike timer (viewing CAM 2A triggers the 1.67 s sprint immediately, letting 25 s expire strikes the left door directly).
  - **Power Out:** Exact 5 s (1/5, max 20 s) dark -> 5 s (1/5, max 20 s) Freddy glowing + Toreador March -> 2 s (1/5, max 20 s) pitch black -> jumpscare.
  - **Golden Freddy & Cameras:** 1-in-32768 per-second CAM 2B poster roll (rerolled every second when not viewing 2B), 5 s office timer unless monitor is raised, 1-in-1000 per-second hallucinations, and `Chica > Bonnie > Freddy` shared-camera sprite priority.

---

## Support the Project

I'm a student building hardware projects on a tight budget (as you can probably tell from the salvaged car Bluetooth amp and dead tablet speaker). If you liked this port and want to help fund actual new parts and future ESP32 projects so fewer innocent gadgets have to be sacrificed 😁:

[![Buy Me A Coffee](https://img.shields.io/badge/Buy%20Me%20a%20Coffee-ffdd00?style=for-the-badge&logo=buy-me-a-coffee&logoColor=black)](https://buymeacoffee.com/makro552)

---

## Disclaimer

This repository contains only original C firmware and Python extraction tools. No copyrighted images, sprites, audio, or executables from *Five Nights at Freddy's* are included. You need your own legally purchased PC copy of `FiveNightsatFreddys.exe` (v1.132) to pack the assets. This is an unofficial fan project and is not affiliated with Scott Cawthon.

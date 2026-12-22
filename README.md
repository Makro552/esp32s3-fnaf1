# Five Nights at Freddy's 1 on ESP32-S3

A playable C port of Five Nights at Freddy's 1 running natively on an ESP32-S3 N16R8 (16 MB Flash, 8 MB Octal PSRAM) with a 1.8" 160x128 ST7735S SPI TFT display and direct PWM audio output. No SD card and no I2S DAC needed.

No copyrighted sprites, audio, or game files are included in this repo. Instead, a Python script (`tools/pack_assets.py`) extracts the images and sounds locally from your own legally owned PC copy of `FiveNightsatFreddys.exe` (tested with PC v1.132, 605 images / 52 sounds) and packs them into a single flash image (`build/assets.bin`).

---

## Gameplay & Photos

**Full demo with audio** (recorded straight from the salvaged speaker):

https://github.com/user-attachments/assets/c37b5b86-aad4-4902-9530-14458e19b727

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

- Full game flow: boot warning (with the 1-in-100 eyeless Bonnie flash), animated title screen with Freddy twitches and static, *Help Wanted* newspaper, night intro screens, Nights 1-5, unlockable 6th Night, Custom Night (0-20 AI + `1/9/8/7`), 3 completion stars saved to NVS, 5 -> 6 AM screen, and all three endings (Paycheck, Overtime, Pink Slip).
- Office & all 11 cameras: 240x128 panoramic office that pans toward the last door/light you used, animated doors, hallway lights, spinning desk fan, Freddy nose honk, camera panning with edge holds, signal loss on movement, Foxy's CAM 2A sprint, audio-only Kitchen (CAM 6), hallucinations, and room easter eggs.
- Original sound: 24 short SFX loaded into PSRAM plus 11 longer tracks streamed directly from Flash (all 5 uncut Phone Guy calls, title music, Toreador March, ambience, tension track, Pirate Song, and Circus).
- Controls: works with 5 basic push buttons or an auto-detected M5Stack CardKB over I2C (or both at the same time).
- Two small intentional changes vs PC: added confetti on the 6 AM screen, and Golden Freddy's jumpscare goes to Game Over instead of crashing/rebooting the ESP32.

---

## Parts List

- **ESP32-S3 N16R8** dev board (16 MB QIO Flash + 8 MB Octal PSRAM)
- **1.8" ST7735S SPI TFT** display (160x128, 3.3 V)
- **Small analog mono amplifier** (e.g. 8002B, PAM8403, or LM386) + **8 Ohm speaker**
- **15 kOhm resistor** (10 kOhm-22 kOhm works) + **100 nF ceramic capacitor** (104, non-polarized)
- **Controls:** M5Stack CardKB (I2C) and/or 5 tactile push buttons

### Build Note (Salvaged Hardware Edition)
I built this on a student budget, so instead of buying an I2S DAC module I raided whatever dead electronics I had lying around:
- Amp: an `8002B` mono amp salvaged from an old car Bluetooth handsfree speaker (`ZYB-BYL02`). Since the ESP32-S3 doesn't have Classic Bluetooth audio, I desoldered three tiny SMD parts with a regular soldering iron (no hot-air station, just patience) to cut off the old BT chip, bridged Pin 1 (`SHDN`) to `GND` with a thin copper wire so the amp stays on, and fed `GPIO 6` into its input through a `15 kOhm` resistor and a `100 nF` (`104`) ceramic cap.
- Speaker: pulled out of a broken Samsung Galaxy Tab S6 Lite (~7.3 Ohm).
- Why PWM instead of I2S PDM: I tried ESP32-S3's built-in `I2S PDM TX` first, but it had annoying crackling even when muted (unplugging `GPIO 6` made it dead silent, so the amp itself wasn't the problem). Switching to 78.125 kHz 10-bit LEDC PWM updated at 32 kHz (with basic dithering) fixed it: at silence it sits flat at 50% duty cycle (`512/1024`) and stays quiet.

*(Note: I'm a student learning as I go, so I used an AI coding assistant for parts of the C/Python code while I salvaged and soldered the hardware, tested the game mechanics, and debugged everything on the board.)*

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
Feed `GPIO 6` through a series resistor and DC-blocking capacitor into the audio input of an analog amp:
```text
ESP32 GPIO 6 ──[ 15 kOhm ]──( 100 nF / 104 )──> Amp Audio IN
```
- **Amp power:** For a regular standalone amp module (`PAM8403`, `8002B`, `LM386`), power it from **`5V` (`VBUS`)** instead of `3V3` so loud jumpscare peaks don't dip the ESP32's 3.3 V regulator or cause resets. (On my own salvaged car BT board I wired it to `3V3` only because its old 3.7 V LiPo rail still has the dead BT chip attached.)
- If you use long jumper wires and hear hiss, add a `1 kOhm-4.7 kOhm` + `10 nF` RC low-pass filter to `GND` before the `15 kOhm` resistor. (`GPIO 1, 2` and `39-42` are left free if you want to hook up an I2S DAC or microSD reader instead.)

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

## Technical Notes

### Memory & Core Split
```text
+------------------------------------------------------------------------+
| ESP32-S3 N16R8 (240 MHz Dual-Core, 16 MB QIO Flash, 8 MB Octal PSRAM)  |
+-----------------------------------+------------------------------------+
| Core 0:                           | Core 1:                            |
| - logic_task (100 Hz AI & input)  | - render_task (30 FPS SPI2 DMA)    |
| - audio_task (6ch PCM16 mixer +   | - Reads small RenderSnapshot       |
|   2 Flash IMA-ADPCM4 streams)     | - Blits PSRAM -> internal DMA FB   |
| - 32 kHz timer ISR -> 78 kHz PWM  | - Split 2x20 KB DMA @ 26 MHz       |
+-----------------------------------+------------------------------------+

16 MB Flash Partition Table (partitions.csv)
  0x009000  nvs       (24 KB)     Saved night, stars (0-3), unlocks, Custom AI
  0x00F000  phy_init  (4 KB)
  0x010000  factory   (2 MB)      App binary (~335 KB, 84% free)
  0x210000  assets    (13.94 MB)  FNF1 pack (10.06 MB, 3.88 MB free)
```

- PSRAM (8 MB Octal): 6.46 MB used for 167 preloaded assets (143 sprites + 24 short 16 kHz PCM SFX), leaving ~1.5 MB free.
- Internal SRAM: ~266 KB free after boot. Two 160x128 RGB565 framebuffers (`2 x 40,960 B`) sit in internal DMA SRAM.
- Display (`main/lcd.c`): Each frame goes out as two `20,480 B` SPI DMA transfers at 26 MHz to stay under the ESP32-S3's 32 KB hardware SPI DMA limit. Core 0 and Core 1 only share a small spinlock-copied `RenderSnapshot` (~100 B).
- Audio (`main/audio.c`): 78.125 kHz 10-bit LEDC PWM updated at 32 kHz from an `IRAM_ATTR` timer ISR reading a 2048-sample ring buffer (linear interpolation + simple error-diffusion dithering). The mixer has 2 loop channels + 4 one-shot channels (so UI clicks don't cut off gameplay cues) plus 2 Flash IMA-ADPCM4 streams (one for Phone Guy with ducking, one for ambience/music).
- Asset packer (`tools/fnaf_exe_reader.py`, `tools/pack_assets.py`): Reads the Clickteam Fusion 2.5 bank offsets in a single `mmap` pass and decodes only the 147 images and 35 sounds actually used. Distant Freddy camera frames (`CAM 1B`, `4A`, `4B`, `7`) use a small peak-preserving downscaler so his tiny white eyes don't vanish when scaled down to 160x128.

### Gameplay Mechanics (`main/fnaf_engine.c`)
Based on community-documented PC v1.132 behavior:
- Clock & power: 90 s for 12 AM + 5 x 89 s for 1-5 AM (535 s total, keeps ticking during Power Out so hitting 6 AM during Toreador March still counts as a win). Power starts at `999` (`floor(power / 10)%`), drains by usage bar every second, plus passive night drain (Nights 2-5+) and Foxy door drain (`1%, 6%, 11%...`).
- Bonnie (4.97 s) & Chica (4.98 s): Room transition paths, retreat to `1B` / `4A` when blocked, enter office and jam the door/light when left open, jumpscare on monitor drop or forced drop after 30 s with the monitor up.
- Freddy (3.02 s): Follows `1A -> 1B -> 7 -> 6 -> 4A -> 4B -> Office`, waits for Bonnie & Chica to leave 1A, uses the AI-scaled movement delay that resets while watching his camera, plays Toreador March in CAM 6, and uses the CAM 4B stall/retreat behavior (so 4/20 strategy works).
- Foxy (5.01 s): Stalled while viewing any camera, plus the random monitor-down lockout (`0.83-17.48 s`). At Stage 3 a 25 s timer starts; checking CAM 2A triggers his sprint right away, or letting the 25 s run out hits the left door.
- Power Out, Golden Freddy & easter eggs: Randomized Power Out phases (dark -> glowing Freddy + Toreador March -> black -> jumpscare), 1-in-32768 CAM 2B Golden Freddy poster roll with 5 s office timer, hallucinations, and `Chica > Bonnie > Freddy` shared-camera sprite priority.

---

## Support the Project

I'm a student building hardware projects on a tight budget (as you can probably tell from the salvaged car Bluetooth amp and dead tablet speaker). If you liked this port and want to help fund actual new parts and future ESP32 projects so fewer innocent gadgets have to be sacrificed 😁:

[![Buy Me A Coffee](https://img.shields.io/badge/Buy%20Me%20a%20Coffee-ffdd00?style=for-the-badge&logo=buy-me-a-coffee&logoColor=black)](https://buymeacoffee.com/makro552)

---

## Disclaimer

This repository contains only original C firmware and Python extraction tools. No copyrighted images, sprites, audio, or executables from *Five Nights at Freddy's* are included. You need your own legally purchased PC copy of `FiveNightsatFreddys.exe` (v1.132) to pack the assets. This is an unofficial fan project and is not affiliated with Scott Cawthon.

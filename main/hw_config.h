#pragma once

// =============================================================================
// Hardware Configuration for ESP32-S3 N16R8 + ST7735S (160x128)
// Strictly avoids GPIO 26-37 (flash/PSRAM), strapping 0/3/45/46, USB 19/20, UART0 43/44
// =============================================================================

// --- ST7735S Display (SPI2_HOST @ 26 MHz, landscape 160x128) ---
#define LCD_PIN_SCLK    12  // SCK
#define LCD_PIN_MOSI    11  // SDA
#define LCD_PIN_CS      10  // CS
#define LCD_PIN_DC      9   // DC
#define LCD_PIN_RST     8   // RCS / RES
#define LCD_PIN_BL      7   // BL (backlight; set -1 if wired to 3V3)

#define LCD_SPI_HZ      (26 * 1000 * 1000)
#define LCD_W           160
#define LCD_H           128

// MADCTL bits: MY=0x80 MX=0x40 MV=0x20 BGR=0x08
// 0xA0 = MY|MV -> landscape orientation
#define LCD_MADCTL      0xA0
#define LCD_INVERT      0   // 1 = INVON if colours look negative
#define LCD_X_OFFSET    0
#define LCD_Y_OFFSET    0

// --- 5 Physical Tactile Buttons (Active-LOW, internal pull-up to 3.3V) ---
#define BTN_L_DOOR_PIN  13
#define BTN_L_LIGHT_PIN 14
#define BTN_MONITOR_PIN 15
#define BTN_R_LIGHT_PIN 16
#define BTN_R_DOOR_PIN  17

// --- Optional M5Stack CardKB (I2C0 @ 0x5F, auto-detected at boot) ---
#define CARDKB_SDA_PIN  4
#define CARDKB_SCL_PIN  5
#define CARDKB_I2C_ADDR 0x5F

// --- Audio (LEDC 78.125 kHz 10-bit PWM on GPIO 6 -> 8002B analog amp via RC filter) ---
#define AUDIO_PWM_OUT_PIN 6
#define AUDIO_PDM_OUT_PIN AUDIO_PWM_OUT_PIN
#define AUDIO_SAMPLE_RATE 16000

// --- Reserved for optional external I2S MAX98357A & microSD ---
// I2S MAX98357A: BCLK = GPIO 1, LRC = GPIO 2, DIN = GPIO 6
// microSD SPI3 : SCLK = GPIO 39, MOSI = GPIO 40, MISO = GPIO 41, CS = GPIO 42

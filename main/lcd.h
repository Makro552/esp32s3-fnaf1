#pragma once
#include <stdint.h>

// Big-endian RGB565 colour macro (stored pre-swapped in framebuffer for zero-copy DMA)
#define RGB565_BE(r, g, b) \
    ((uint16_t)(__builtin_bswap16((uint16_t)((((r) & 0xF8) << 8) | (((g) & 0xFC) << 3) | ((b) >> 3)))))

#define COL_BLACK       RGB565_BE(0, 0, 0)
#define COL_WHITE       RGB565_BE(255, 255, 255)
#define COL_RED         RGB565_BE(235, 30, 30)
#define COL_DARK_RED    RGB565_BE(110, 12, 12)
#define COL_GREEN       RGB565_BE(40, 235, 70)
#define COL_YELLOW      RGB565_BE(245, 215, 45)
#define COL_AMBER       RGB565_BE(220, 145, 35)
#define COL_CYAN        RGB565_BE(60, 220, 235)
#define COL_GRAY        RGB565_BE(110, 115, 125)
#define COL_DARK_GRAY   RGB565_BE(32, 34, 42)
#define COL_SILVER      RGB565_BE(175, 182, 195)

// Initialize ST7735S display and allocate two internal DMA framebuffers.
void lcd_init(void);

// Returns the current backbuffer (160 x 128 big-endian RGB565) for Core 1 rendering.
uint16_t *lcd_get_backbuffer(void);

// Asynchronously DMA-flushes the backbuffer to the ST7735S and swaps buffers.
void lcd_present_async(void);

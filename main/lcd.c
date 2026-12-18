#include "lcd.h"
#include "hw_config.h"
#include <assert.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/spi_master.h"
#include "driver/gpio.h"
#include "esp_heap_caps.h"
#include "esp_log.h"

static const char *TAG = "lcd";

#define FB_PIXELS   (LCD_W * LCD_H)
#define FB_BYTES    (FB_PIXELS * 2)
#define HALF_PIXELS (FB_PIXELS / 2)
#define HALF_BYTES  (FB_BYTES / 2) // 20,480 B < 32,768 B ESP32-S3 SPI_LL_DMA_MAX_BIT_LEN

static spi_device_handle_t s_spi;
static uint16_t *s_fb[2] = { NULL, NULL };
static int s_back_idx = 0;
static int s_inflight_cnt = 0;
static spi_transaction_t s_frame_trans[2];

static void send_polling(int dc, const void *data, size_t len)
{
    if (!len) return;
    gpio_set_level(LCD_PIN_DC, dc);
    spi_transaction_t t = {
        .length = len * 8,
        .tx_buffer = data,
    };
    ESP_ERROR_CHECK(spi_device_polling_transmit(s_spi, &t));
}

static void cmd(uint8_t c, const uint8_t *args, size_t n)
{
    send_polling(0, &c, 1);
    if (n) send_polling(1, args, n);
}

#define CMD(c, ...) do { const uint8_t a_[] = { __VA_ARGS__ }; cmd((c), a_, sizeof(a_)); } while (0)

static void set_window(int x, int y, int w, int h)
{
    int x0 = x + LCD_X_OFFSET, x1 = x0 + w - 1;
    int y0 = y + LCD_Y_OFFSET, y1 = y0 + h - 1;
    CMD(0x2A, (uint8_t)(x0 >> 8), (uint8_t)(x0 & 0xFF), (uint8_t)(x1 >> 8), (uint8_t)(x1 & 0xFF));
    CMD(0x2B, (uint8_t)(y0 >> 8), (uint8_t)(y0 & 0xFF), (uint8_t)(y1 >> 8), (uint8_t)(y1 & 0xFF));
    cmd(0x2C, NULL, 0);
}

void lcd_init(void)
{
    gpio_config_t io = {
        .pin_bit_mask = (1ULL << LCD_PIN_DC) | (1ULL << LCD_PIN_RST)
#if LCD_PIN_BL >= 0
                        | (1ULL << LCD_PIN_BL)
#endif
                        ,
        .mode = GPIO_MODE_OUTPUT,
    };
    ESP_ERROR_CHECK(gpio_config(&io));
#if LCD_PIN_BL >= 0
    gpio_set_level(LCD_PIN_BL, 0);
#endif

    spi_bus_config_t bus = {
        .sclk_io_num = LCD_PIN_SCLK,
        .mosi_io_num = LCD_PIN_MOSI,
        .miso_io_num = -1,
        .quadwp_io_num = -1,
        .quadhd_io_num = -1,
        .max_transfer_sz = FB_BYTES + 64,
    };
    ESP_ERROR_CHECK(spi_bus_initialize(SPI2_HOST, &bus, SPI_DMA_CH_AUTO));

    spi_device_interface_config_t dev = {
        .clock_speed_hz = LCD_SPI_HZ,
        .mode = 0,
        .spics_io_num = LCD_PIN_CS,
        .queue_size = 4,
    };
    ESP_ERROR_CHECK(spi_bus_add_device(SPI2_HOST, &dev, &s_spi));

    for (int i = 0; i < 2; i++) {
        s_fb[i] = (uint16_t *)heap_caps_aligned_alloc(32, FB_BYTES, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
        assert(s_fb[i] != NULL);
        memset(s_fb[i], 0, FB_BYTES);
    }

    // Hardware reset
    gpio_set_level(LCD_PIN_RST, 1);
    vTaskDelay(pdMS_TO_TICKS(10));
    gpio_set_level(LCD_PIN_RST, 0);
    vTaskDelay(pdMS_TO_TICKS(20));
    gpio_set_level(LCD_PIN_RST, 1);
    vTaskDelay(pdMS_TO_TICKS(150));

    cmd(0x01, NULL, 0); vTaskDelay(pdMS_TO_TICKS(150)); // SWRESET
    cmd(0x11, NULL, 0); vTaskDelay(pdMS_TO_TICKS(500)); // SLPOUT
    CMD(0xB1, 0x01, 0x2C, 0x2D);                        // FRMCTR1
    CMD(0xB2, 0x01, 0x2C, 0x2D);                        // FRMCTR2
    CMD(0xB3, 0x01, 0x2C, 0x2D, 0x01, 0x2C, 0x2D);      // FRMCTR3
    CMD(0xB4, 0x07);                                    // INVCTR
    CMD(0xC0, 0xA2, 0x02, 0x84);                        // PWCTR1
    CMD(0xC1, 0xC5);                                    // PWCTR2
    CMD(0xC2, 0x0A, 0x00);                              // PWCTR3
    CMD(0xC3, 0x8A, 0x2A);                              // PWCTR4
    CMD(0xC4, 0x8A, 0xEE);                              // PWCTR5
    CMD(0xC5, 0x0E);                                    // VMCTR1
    cmd(LCD_INVERT ? 0x21 : 0x20, NULL, 0);             // INVON / INVOFF
    CMD(0x36, LCD_MADCTL);                              // MADCTL
    CMD(0x3A, 0x05);                                    // COLMOD 16-bit
    CMD(0xE0, 0x02, 0x1c, 0x07, 0x12, 0x37, 0x32, 0x29, 0x2d,
              0x29, 0x25, 0x2B, 0x39, 0x00, 0x01, 0x03, 0x10);
    CMD(0xE1, 0x03, 0x1d, 0x07, 0x06, 0x2E, 0x2C, 0x29, 0x2D,
              0x2E, 0x2E, 0x37, 0x3F, 0x00, 0x00, 0x02, 0x10);
    cmd(0x13, NULL, 0); vTaskDelay(pdMS_TO_TICKS(10));  // NORON

    // Clear screen synchronously before turning display on (in two <32KB chunks)
    set_window(0, 0, LCD_W, LCD_H);
    send_polling(1, s_fb[0], HALF_BYTES);
    send_polling(1, s_fb[0] + HALF_PIXELS, HALF_BYTES);

    cmd(0x29, NULL, 0); vTaskDelay(pdMS_TO_TICKS(100)); // DISPON
#if LCD_PIN_BL >= 0
    gpio_set_level(LCD_PIN_BL, 1);
#endif
    ESP_LOGI(TAG, "ST7735S double-buffered DMA init OK (%dx%d @ %d MHz)",
             LCD_W, LCD_H, LCD_SPI_HZ / 1000000);
}

uint16_t *lcd_get_backbuffer(void)
{
    return s_fb[s_back_idx];
}

void lcd_present_async(void)
{
    while (s_inflight_cnt > 0) {
        spi_transaction_t *rtrans = NULL;
        ESP_ERROR_CHECK(spi_device_get_trans_result(s_spi, &rtrans, portMAX_DELAY));
        s_inflight_cnt--;
    }

    set_window(0, 0, LCD_W, LCD_H);
    gpio_set_level(LCD_PIN_DC, 1);

    for (int i = 0; i < 2; i++) {
        memset(&s_frame_trans[i], 0, sizeof(spi_transaction_t));
        s_frame_trans[i].length = HALF_BYTES * 8;
        s_frame_trans[i].tx_buffer = s_fb[s_back_idx] + (i * HALF_PIXELS);
        ESP_ERROR_CHECK(spi_device_queue_trans(s_spi, &s_frame_trans[i], portMAX_DELAY));
        s_inflight_cnt++;
    }

    s_back_idx ^= 1;
}

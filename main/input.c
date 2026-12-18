#include "input.h"
#include "hw_config.h"
#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "esp_log.h"

static const char *TAG = "input";

#define DEBOUNCE_US 25000

typedef struct {
    int pin;
    uint32_t action;
    bool stable_pressed;
    bool last_raw;
    int64_t last_change_us;
} DebouncedBtn;

static DebouncedBtn s_btns[5] = {
    { BTN_L_DOOR_PIN,  ACT_L_DOOR,  false, false, 0 },
    { BTN_L_LIGHT_PIN, ACT_L_LIGHT, false, false, 0 },
    { BTN_MONITOR_PIN, ACT_MONITOR, false, false, 0 },
    { BTN_R_LIGHT_PIN, ACT_R_LIGHT, false, false, 0 },
    { BTN_R_DOOR_PIN,  ACT_R_DOOR,  false, false, 0 },
};

static volatile bool s_cardkb_present = false;
static uint8_t s_cardkb_err_cnt = 0;
static i2c_master_bus_handle_t s_i2c_bus = NULL;
static i2c_master_dev_handle_t s_cardkb_dev = NULL;

void input_init(void)
{
    uint64_t mask = 0;
    for (int i = 0; i < 5; i++) {
        mask |= (1ULL << s_btns[i].pin);
    }

    gpio_config_t io = {
        .pin_bit_mask = mask,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    ESP_ERROR_CHECK(gpio_config(&io));

    // Probe optional M5Stack CardKB on I2C0
    i2c_master_bus_config_t bus_cfg = {
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .i2c_port = I2C_NUM_0,
        .scl_io_num = CARDKB_SCL_PIN,
        .sda_io_num = CARDKB_SDA_PIN,
        .glitch_ignore_cnt = 7,
        .flags.enable_internal_pullup = true,
    };

    if (i2c_new_master_bus(&bus_cfg, &s_i2c_bus) == ESP_OK) {
        if (i2c_master_probe(s_i2c_bus, CARDKB_I2C_ADDR, 25) == ESP_OK) {
            i2c_device_config_t dev_cfg = {
                .dev_addr_length = I2C_ADDR_BIT_LEN_7,
                .device_address = CARDKB_I2C_ADDR,
                .scl_speed_hz = 100000,
            };
            if (i2c_master_bus_add_device(s_i2c_bus, &dev_cfg, &s_cardkb_dev) == ESP_OK) {
                s_cardkb_present = true;
                ESP_LOGI(TAG, "M5Stack CardKB detected at 0x%02X (SDA=%d, SCL=%d)",
                         CARDKB_I2C_ADDR, CARDKB_SDA_PIN, CARDKB_SCL_PIN);
            }
        } else {
            ESP_LOGI(TAG, "CardKB not connected (5-button GPIO mode active)");
        }
    }
}

bool input_has_cardkb(void)
{
    return s_cardkb_present;
}

InputEvent input_poll(int64_t now_us)
{
    InputEvent ev = { .pressed = 0, .held = 0, .direct_cam = -1 };

    for (int i = 0; i < 5; i++) {
        bool raw = (gpio_get_level((gpio_num_t)s_btns[i].pin) == 0);
        if (raw != s_btns[i].last_raw) {
            s_btns[i].last_raw = raw;
            s_btns[i].last_change_us = now_us;
        } else if ((now_us - s_btns[i].last_change_us) >= DEBOUNCE_US) {
            if (raw != s_btns[i].stable_pressed) {
                s_btns[i].stable_pressed = raw;
                if (raw) {
                    ev.pressed |= s_btns[i].action;
                }
            }
        }
        if (s_btns[i].stable_pressed) {
            ev.held |= s_btns[i].action;
        }
    }

    // 5-button GPIO chord: hold one LIGHT button and press the other -> Mute Call / Back
    const uint32_t chord = ACT_L_LIGHT | ACT_R_LIGHT;
    if ((ev.held & chord) == chord && (ev.pressed & chord)) {
        ev.pressed = (ev.pressed & ~chord) | ACT_MUTE_CALL;
    }

    if (s_cardkb_present && s_cardkb_dev != NULL) {
        uint8_t key = 0;
        esp_err_t err = i2c_master_receive(s_cardkb_dev, &key, 1, 10);
        if (err == ESP_OK) {
            s_cardkb_err_cnt = 0;
        } else {
            if (++s_cardkb_err_cnt >= 10) {
                s_cardkb_present = false;
                ESP_LOGW(TAG, "CardKB disconnected (I2C errors) - falling back to 5-button GPIO mode");
            }
            key = 0;
        }
        if (key != 0) {
            switch (key) {
                case 'a': case 'A': case 0xB4: ev.pressed |= ACT_L_DOOR;  break;
                case 'q': case 'Q': case 'w': case 'W': ev.pressed |= ACT_L_LIGHT; break;
                case ' ': case '\r': case '\n': ev.pressed |= ACT_MONITOR; break;
                case 'e': case 'E': case 'r': case 'R': ev.pressed |= ACT_R_LIGHT; break;
                case 'd': case 'D': case 0xB7: ev.pressed |= ACT_R_DOOR;  break;
                case 'n': case 'N': case 'h': case 'H': case 'b': case 'B':
                    ev.pressed |= ACT_NOSE_HONK;
                    break;
                case 'z': case 'Z': case ',': case 0xB6:
                    ev.pressed |= ACT_VOL_DOWN;
                    break;
                case 'x': case 'X': case '.': case '+': case '=': case 0xB5:
                    ev.pressed |= ACT_VOL_UP;
                    break;
                case 'm': case 'M':
                    ev.pressed |= ACT_MUTE;
                    break;
                case 'k': case 'K': case 'c': case 'C': case 0x1B: case 0x08:
                    ev.pressed |= ACT_MUTE_CALL;
                    break;
                case '1': ev.direct_cam = 0;  break; // CAM 1A
                case '2': ev.direct_cam = 1;  break; // CAM 1B
                case '3': ev.direct_cam = 2;  break; // CAM 1C
                case '4': ev.direct_cam = 3;  break; // CAM 2A
                case '5': ev.direct_cam = 4;  break; // CAM 2B
                case '6': ev.direct_cam = 5;  break; // CAM 3
                case '7': ev.direct_cam = 6;  break; // CAM 4A
                case '8': ev.direct_cam = 7;  break; // CAM 4B
                case '9': ev.direct_cam = 8;  break; // CAM 5
                case '0': ev.direct_cam = 9;  break; // CAM 6
                case '-': ev.direct_cam = 10; break; // CAM 7
                default: break;
            }
        }
    }

    return ev;
}

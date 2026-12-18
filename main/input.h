#pragma once
#include <stdint.h>
#include <stdbool.h>

typedef enum {
    ACT_NONE      = 0,
    ACT_L_DOOR    = (1 << 0),
    ACT_L_LIGHT   = (1 << 1),
    ACT_MONITOR   = (1 << 2),
    ACT_R_LIGHT   = (1 << 3),
    ACT_R_DOOR    = (1 << 4),
    ACT_NOSE_HONK = (1 << 5),
    ACT_VOL_DOWN  = (1 << 6),
    ACT_VOL_UP    = (1 << 7),
    ACT_MUTE      = (1 << 8),
    ACT_MUTE_CALL = (1 << 9),
} InputAction;

typedef struct {
    uint32_t pressed;     // Rising-edge button presses (InputAction bitmask)
    uint32_t held;        // Currently held actions (InputAction bitmask)
    int8_t   direct_cam;  // 0..10 if CardKB number key jumped directly to a cam, else -1
} InputEvent;

// Configure 5 GPIO buttons + probe optional M5Stack CardKB on I2C0.
void input_init(void);

// Non-blocking poll with 25 ms software debounce.
InputEvent input_poll(int64_t now_us);

// Returns true if CardKB was detected at boot.
bool input_has_cardkb(void);

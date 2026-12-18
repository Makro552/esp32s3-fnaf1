#pragma once
#include <stdbool.h>
#include "fnaf_assets.h"

typedef enum {
    SFX_NONE = 0,
    SFX_DOOR_SLAM,
    SFX_LIGHT_HUM,
    SFX_CAM_OPEN,
    SFX_CAM_CLOSE,
    SFX_CAM_SWITCH,
    SFX_FOOTSTEPS,
    SFX_FOXY_RUN,
    SFX_FOXY_KNOCK,
    SFX_FREDDY_LAUGH,
    SFX_KITCHEN_POTS,
    SFX_POWER_OUT,
    SFX_FREDDY_MUSIC,
    SFX_JUMPSCARE,
    SFX_JUMPSCARE_GF,
    SFX_6AM_CHIME,
    SFX_CHEER_6AM,
    SFX_BUTTON_LOCKED,
    SFX_NOSE_HONK,
    SFX_WINDOW_SCARE,
    SFX_FAN_LOOP,
    SFX_TITLE_MUSIC,
    SFX_STATIC,
    SFX_BREATH,
    SFX_GARBLE,
    SFX_GF_GIGGLE,
    SFX_ROBOTVOICE,
} AudioSfx;

// Initialize LEDC 78.125 kHz 10-bit PWM audio output on AUDIO_PWM_OUT_PIN (GPIO 6) & mixer task.
void audio_init(void);

// Non-blocking sound trigger (one-shot SFX, default or explicit gain_q8 0..256).
void audio_play(AudioSfx sfx);
void audio_play_gain(AudioSfx sfx, uint16_t gain_q8);

// Synchronize continuous ambient loops (title music, desk fan, camera static, light hum).
void audio_sync_state(const RenderSnapshot *snap);

// Volume controls (CardKB X/Z/M): 0..100%.
void audio_volume_step(int delta_pct);
void audio_toggle_mute(void);
int  audio_get_volume_pct(void);
bool audio_is_muted(void);

// Phone Guy & atmospheric tracks streamed directly from Flash (zero PSRAM used).
void audio_start_phone_call(uint8_t night);
void audio_stop_phone_call(void);
bool audio_is_phone_active(void);
void audio_set_ambient_stream(AssetID asset_id, bool loop, uint16_t gain_q8);
void audio_play_ambient_oneshot(AssetID asset_id, uint16_t gain_q8);

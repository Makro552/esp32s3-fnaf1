#include "audio.h"
#include "hw_config.h"
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/portmacro.h"
#include "driver/ledc.h"
#include "driver/gptimer.h"
#include "driver/gpio.h"
#include "hal/ledc_ll.h"
#include "esp_attr.h"
#include "esp_partition.h"
#include "esp_log.h"

static const char *TAG = "audio";

#define MIX_CHANNELS   6        // 2 continuous loop channels + 4 one-shot SFX channels
#define MIX_CHUNK_LEN  128      // 128 x 16 kHz = 256 x 32 kHz interpolated PWM frames (8 ms)
#define PWM_CARRIER_HZ 78125    // 80 MHz APB / 1024 -> exact integer 10-bit carrier
#define PWM_CENTER     512
#define PWM_MIN_DUTY   64
#define PWM_MAX_DUTY   960
#define RB_SIZE        2048
#define RB_MASK        (RB_SIZE - 1)

typedef struct {
    const int16_t *pcm;
    uint32_t len_samples;
    uint32_t pos;
    AudioSfx sfx;
    uint16_t gain_q8; // 0..256
    bool active;
    bool loop;
    uint32_t seq;
} MixChannel;

static DRAM_ATTR uint16_t s_rb[RB_SIZE];
static DRAM_ATTR volatile uint32_t s_rb_wr = 0;
static DRAM_ATTR volatile uint32_t s_rb_rd = 0;

static gptimer_handle_t s_timer = NULL;
static portMUX_TYPE s_mix_lock = portMUX_INITIALIZER_UNLOCKED;
static MixChannel s_ch[MIX_CHANNELS];
static uint32_t s_seq_counter = 1;
static int s_volume_pct = 65; // Balanced default for 8002B @ 3.3V (56k/15k gain)
static bool s_muted = false;
static bool s_audio_ready = false;

static const esp_partition_t *s_assets_part = NULL;
static uint8_t s_phone_req_night = 0;
static bool s_phone_stop_req = false;
static volatile bool s_phone_playing = false;

static AssetID s_amb_loop_asset = ASSET_COUNT;
static uint16_t s_amb_loop_gain = 0;
static bool s_amb_req_dirty = false;
static AssetID s_amb_oneshot_req = ASSET_COUNT;
static uint16_t s_amb_oneshot_gain = 0;

typedef struct {
    bool active;
    bool loop;
    AssetID asset_id;
    uint16_t gain_q8;
    uint16_t sample_rate;
    uint32_t flash_start;
    uint32_t flash_pos;
    uint32_t flash_end;
    int32_t pred;
    int idx;
    uint8_t chunk[512];
    uint16_t chunk_len;
    uint16_t chunk_pos;
    bool have_high_nib;
    uint8_t cached_byte;
    uint8_t sub_phase;
    int32_t prev_s;
    int32_t cur_s;
} AdpcmStream;

static const uint16_t k_ima_step[89] = {
    7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31, 34, 37, 41, 45,
    50, 55, 60, 66, 73, 80, 88, 97, 107, 118, 130, 143, 157, 173, 190, 209, 230,
    253, 279, 307, 337, 371, 408, 449, 494, 544, 598, 658, 724, 796, 876, 963,
    1060, 1166, 1282, 1411, 1552, 1707, 1878, 2066, 2272, 2499, 2749, 3024, 3327,
    3660, 4026, 4428, 4871, 5358, 5894, 6484, 7132, 7845, 8630, 9493, 10442, 11487,
    12635, 13899, 15289, 16818, 18500, 20350, 22385, 24623, 27086, 29794, 32767,
};
static const int8_t k_ima_index[16] = { -1, -1, -1, -1, 2, 4, 6, 8, -1, -1, -1, -1, 2, 4, 6, 8 };

static inline int32_t ima_decode_nibble(uint8_t nib, int32_t *pred, int *idx)
{
    int step = k_ima_step[*idx];
    int32_t delta = step >> 3;
    if (nib & 4) delta += step;
    if (nib & 2) delta += (step >> 1);
    if (nib & 1) delta += (step >> 2);
    int32_t p = *pred + ((nib & 8) ? -delta : delta);
    if (p > 32767) p = 32767;
    else if (p < -32768) p = -32768;
    *pred = p;
    int i = *idx + k_ima_index[nib & 0x0F];
    if (i < 0) i = 0;
    else if (i > 88) i = 88;
    *idx = i;
    return p;
}

static bool adpcm_start_stream(AdpcmStream *st, AssetID asset_id, bool loop, uint16_t gain_q8)
{
    if (!s_assets_part || asset_id >= ASSET_COUNT) {
        st->active = false;
        return false;
    }
    const AssetSlot *slot = &g_assets[asset_id];
    if (!(slot->flags & ASSET_FLAG_ADPCM4) || slot->byte_size == 0) {
        st->active = false;
        return false;
    }
    memset(st, 0, sizeof(*st));
    st->active = true;
    st->loop = loop;
    st->asset_id = asset_id;
    st->gain_q8 = gain_q8;
    st->sample_rate = (slot->w >= 8000) ? slot->w : 8000;
    st->flash_start = slot->flash_offset;
    st->flash_pos = slot->flash_offset;
    st->flash_end = slot->flash_offset + slot->byte_size;
    return true;
}

static int32_t adpcm_next_sample(AdpcmStream *st)
{
    if (!st->active || !s_assets_part) return 0;

    if (st->sample_rate < AUDIO_SAMPLE_RATE && st->sub_phase == 1) {
        st->sub_phase = 0;
        return st->cur_s;
    }

    uint8_t nib = 0;
    if (st->have_high_nib) {
        nib = (st->cached_byte >> 4) & 0x0F;
        st->have_high_nib = false;
    } else {
        if (st->chunk_pos >= st->chunk_len) {
            if (st->flash_pos >= st->flash_end) {
                if (st->loop) {
                    st->flash_pos = st->flash_start;
                    st->pred = 0;
                    st->idx = 0;
                    st->chunk_len = 0;
                    st->chunk_pos = 0;
                    st->have_high_nib = false;
                    st->sub_phase = 0;
                    st->prev_s = 0;
                    st->cur_s = 0;
                } else {
                    st->active = false;
                    return 0;
                }
            }
            uint32_t rem = st->flash_end - st->flash_pos;
            uint32_t to_read = (rem > sizeof(st->chunk)) ? sizeof(st->chunk) : rem;
            if (esp_partition_read(s_assets_part, st->flash_pos, st->chunk, to_read) != ESP_OK) {
                st->active = false;
                return 0;
            }
            st->flash_pos += to_read;
            st->chunk_len = (uint16_t)to_read;
            st->chunk_pos = 0;
        }
        uint8_t b = st->chunk[st->chunk_pos++];
        st->cached_byte = b;
        st->have_high_nib = true;
        nib = b & 0x0F;
    }

    st->prev_s = st->cur_s;
    st->cur_s = ima_decode_nibble(nib, &st->pred, &st->idx);
    if (st->sample_rate < AUDIO_SAMPLE_RATE) {
        st->sub_phase = 1;
        return (st->prev_s + st->cur_s) >> 1;
    }
    return st->cur_s;
}

static bool IRAM_ATTR audio_timer_isr(gptimer_handle_t timer,
                                      const gptimer_alarm_event_data_t *edata,
                                      void *user_ctx)
{
    (void)timer;
    (void)edata;
    (void)user_ctx;

    uint32_t rd = s_rb_rd;
    uint16_t duty = PWM_CENTER;
    if (rd != s_rb_wr) {
        duty = s_rb[rd & RB_MASK];
        __asm__ __volatile__("memw" ::: "memory");
        s_rb_rd = rd + 1;
    }

    ledc_dev_t *hw = LEDC_LL_GET_HW();
    ledc_ll_set_duty_int_part(hw, LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0, duty);
    ledc_ll_set_duty_start(hw, LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0, true);
    ledc_ll_ls_channel_update(hw, LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0);
    return false;
}

static AssetID sfx_to_asset(AudioSfx sfx)
{
    switch (sfx) {
        case SFX_DOOR_SLAM:     return ASSET_SND_DOOR_SLAM;
        case SFX_LIGHT_HUM:     return ASSET_SND_LIGHT_HUM;
        case SFX_CAM_OPEN:      return ASSET_SND_CAM_OPEN;
        case SFX_CAM_CLOSE:     return ASSET_SND_CAM_CLOSE;
        case SFX_CAM_SWITCH:    return ASSET_SND_CAM_SWITCH;
        case SFX_FOOTSTEPS:     return ASSET_SND_FOOTSTEPS;
        case SFX_FOXY_RUN:      return ASSET_SND_FOXY_RUN;
        case SFX_FOXY_KNOCK:    return ASSET_SND_FOXY_KNOCK;
        case SFX_FREDDY_LAUGH:  return ASSET_SND_FREDDY_LAUGH;
        case SFX_KITCHEN_POTS:  return ASSET_SND_KITCHEN_POTS;
        case SFX_POWER_OUT:     return ASSET_SND_POWER_OUT;
        case SFX_FREDDY_MUSIC:  return ASSET_SND_FREDDY_MUSIC;
        case SFX_JUMPSCARE:     return ASSET_SND_JUMPSCARE;
        case SFX_JUMPSCARE_GF:  return ASSET_SND_JUMPSCARE_GF;
        case SFX_6AM_CHIME:     return ASSET_SND_6AM_CHIME;
        case SFX_CHEER_6AM:     return ASSET_SND_CHEER_6AM;
        case SFX_BUTTON_LOCKED: return ASSET_SND_BUTTON_LOCKED;
        case SFX_NOSE_HONK:     return ASSET_SND_NOSE_HONK;
        case SFX_WINDOW_SCARE:  return ASSET_SND_WINDOW_SCARE;
        case SFX_FAN_LOOP:      return ASSET_SND_FAN_LOOP;
        case SFX_TITLE_MUSIC:   return ASSET_SND_TITLE_MUSIC;
        case SFX_STATIC:        return ASSET_SND_STATIC;
        case SFX_BREATH:        return ASSET_SND_BREATH;
        case SFX_GARBLE:        return ASSET_SND_GARBLE;
        case SFX_GF_GIGGLE:     return ASSET_SND_GF_GIGGLE;
        case SFX_ROBOTVOICE:    return ASSET_SND_ROBOTVOICE;
        default:                return ASSET_COUNT;
    }
}

static bool lookup_pcm(AudioSfx sfx, const int16_t **out_pcm, uint32_t *out_samples)
{
    AssetID id = sfx_to_asset(sfx);
    if (id >= ASSET_COUNT) return false;
    const AssetSlot *slot = &g_assets[id];
    if (!slot->pixels || !(slot->flags & ASSET_FLAG_PCM16) || slot->byte_size < 2) {
        return false;
    }
    *out_pcm = (const int16_t *)slot->pixels;
    *out_samples = slot->byte_size / sizeof(int16_t);
    return true;
}

static void set_loop_channel(int idx, AudioSfx sfx, uint16_t gain_q8)
{
    if (sfx == SFX_NONE) {
        taskENTER_CRITICAL(&s_mix_lock);
        s_ch[idx].active = false;
        s_ch[idx].sfx = SFX_NONE;
        taskEXIT_CRITICAL(&s_mix_lock);
        return;
    }

    const int16_t *pcm = NULL;
    uint32_t n = 0;
    if (!lookup_pcm(sfx, &pcm, &n)) {
        taskENTER_CRITICAL(&s_mix_lock);
        s_ch[idx].active = false;
        s_ch[idx].sfx = SFX_NONE;
        taskEXIT_CRITICAL(&s_mix_lock);
        return;
    }

    taskENTER_CRITICAL(&s_mix_lock);
    if (s_ch[idx].active && s_ch[idx].sfx == sfx && s_ch[idx].pcm == pcm) {
        s_ch[idx].gain_q8 = gain_q8;
    } else {
        s_ch[idx].pcm = pcm;
        s_ch[idx].len_samples = n;
        s_ch[idx].pos = 0;
        s_ch[idx].sfx = sfx;
        s_ch[idx].gain_q8 = gain_q8;
        s_ch[idx].loop = true;
        s_ch[idx].active = true;
        s_ch[idx].seq = s_seq_counter++;
    }
    taskEXIT_CRITICAL(&s_mix_lock);
}

static inline uint16_t quantize_duty(int32_t val_q8, int32_t *err_q8)
{
    int32_t sum = val_q8 + *err_q8;
    int32_t q = (sum >= 0) ? ((sum + 128) >> 8) : -((-sum + 128) >> 8);
    *err_q8 = sum - (q << 8);
    int32_t duty = PWM_CENTER + q;
    if (duty < PWM_MIN_DUTY) duty = PWM_MIN_DUTY;
    else if (duty > PWM_MAX_DUTY) duty = PWM_MAX_DUTY;
    return (uint16_t)duty;
}

static void audio_task(void *arg)
{
    (void)arg;
    int32_t prev_q8 = 0;
    int32_t err_q8 = 0;
    static AdpcmStream ps;
    static AdpcmStream amb;
    memset(&ps, 0, sizeof(ps));
    memset(&amb, 0, sizeof(amb));
    ps.asset_id = ASSET_COUNT;
    amb.asset_id = ASSET_COUNT;

    ESP_LOGI(TAG, "audio_task running on Core %d (LEDC 78.125 kHz 10-bit PWM @ 32 kHz ISR, GPIO %d)",
             xPortGetCoreID(), AUDIO_PWM_OUT_PIN);

    while (1) {
        uint32_t used = (uint32_t)(s_rb_wr - s_rb_rd);
        if (used > (RB_SIZE - MIX_CHUNK_LEN * 2)) {
            vTaskDelay(pdMS_TO_TICKS(2));
            continue;
        }

        MixChannel local[MIX_CHANNELS];
        int vol_pct;
        uint8_t req_night = 0;
        bool stop_req = false;
        AssetID amb_loop_asset = ASSET_COUNT;
        uint16_t amb_loop_gain = 0;
        bool amb_dirty = false;
        AssetID amb_oneshot = ASSET_COUNT;
        uint16_t amb_oneshot_gain = 0;

        taskENTER_CRITICAL(&s_mix_lock);
        memcpy(local, s_ch, sizeof(local));
        vol_pct = s_muted ? 0 : s_volume_pct;
        req_night = s_phone_req_night;
        s_phone_req_night = 0;
        stop_req = s_phone_stop_req;
        s_phone_stop_req = false;
        amb_loop_asset = s_amb_loop_asset;
        amb_loop_gain = s_amb_loop_gain;
        amb_dirty = s_amb_req_dirty;
        s_amb_req_dirty = false;
        amb_oneshot = s_amb_oneshot_req;
        s_amb_oneshot_req = ASSET_COUNT;
        amb_oneshot_gain = s_amb_oneshot_gain;
        taskEXIT_CRITICAL(&s_mix_lock);

        if (stop_req) {
            ps.active = false;
            s_phone_playing = false;
        }
        if (req_night >= 1 && req_night <= 5 && s_assets_part != NULL) {
            AssetID pid = (AssetID)(ASSET_PHONE_NIGHT1 + (req_night - 1));
            if (adpcm_start_stream(&ps, pid, false, 256)) {
                s_phone_playing = true;
                ESP_LOGI(TAG, "Playing Phone Guy Night %u (%lu KB ADPCM from Flash)",
                         req_night, (unsigned long)(g_assets[pid].byte_size / 1024));
            } else {
                s_phone_playing = false;
            }
        }

        if (amb_oneshot != ASSET_COUNT) {
            adpcm_start_stream(&amb, amb_oneshot, false, amb_oneshot_gain);
        } else if (amb_dirty) {
            if (amb_loop_asset == ASSET_COUNT) {
                amb.active = false;
                amb.asset_id = ASSET_COUNT;
            } else if (!amb.active ||
                       (amb_loop_asset == ASSET_SND_FREDDY_MUSIC && amb.asset_id != amb_loop_asset) ||
                       (amb.loop && amb.asset_id != amb_loop_asset)) {
                adpcm_start_stream(&amb, amb_loop_asset, true, amb_loop_gain);
            } else if (amb.loop && amb.asset_id == amb_loop_asset) {
                amb.gain_q8 = amb_loop_gain;
            }
        } else if (!amb.active && amb_loop_asset != ASSET_COUNT) {
            // One-shot ambient track finished -> resume looping ambience seamlessly
            adpcm_start_stream(&amb, amb_loop_asset, true, amb_loop_gain);
        }

        bool any_active = ps.active || amb.active;
        for (int c = 0; c < MIX_CHANNELS && !any_active; c++) {
            if (local[c].active && local[c].pcm && local[c].len_samples > 0) {
                any_active = true;
            }
        }

        uint32_t wr = s_rb_wr;
        if (vol_pct == 0 || !any_active) {
            // Drain ADPCM streams & PCM channels while muted so SFX never freeze and replay on unmute
            if (vol_pct == 0 && any_active) {
                if (ps.active) {
                    for (int i = 0; i < MIX_CHUNK_LEN; i++) (void)adpcm_next_sample(&ps);
                    if (!ps.active) s_phone_playing = false;
                }
                if (amb.active) {
                    for (int i = 0; i < MIX_CHUNK_LEN; i++) (void)adpcm_next_sample(&amb);
                }
                for (int c = 0; c < MIX_CHANNELS; c++) {
                    MixChannel *ch = &local[c];
                    if (!ch->active || !ch->pcm || ch->len_samples == 0) continue;
                    ch->pos += MIX_CHUNK_LEN;
                    if (ch->pos >= ch->len_samples) {
                        if (ch->loop) {
                            ch->pos %= ch->len_samples;
                        } else {
                            ch->active = false;
                            ch->sfx = SFX_NONE;
                        }
                    }
                }
                taskENTER_CRITICAL(&s_mix_lock);
                for (int c = 0; c < MIX_CHANNELS; c++) {
                    if (s_ch[c].active && s_ch[c].seq == local[c].seq) {
                        s_ch[c].pos = local[c].pos;
                        s_ch[c].active = local[c].active;
                        s_ch[c].sfx = local[c].sfx;
                    }
                }
                taskEXIT_CRITICAL(&s_mix_lock);
            }
            prev_q8 = 0;
            err_q8 = 0;
            for (int i = 0; i < MIX_CHUNK_LEN * 2; i++) {
                s_rb[(wr + i) & RB_MASK] = PWM_CENTER;
            }
            __asm__ __volatile__("memw" ::: "memory");
            s_rb_wr = wr + MIX_CHUNK_LEN * 2;
            continue;
        }

        int32_t scale_q8 = (vol_pct * 260) / 100;
        for (int i = 0; i < MIX_CHUNK_LEN; i++) {
            int32_t acc = 0;
            for (int c = 0; c < MIX_CHANNELS; c++) {
                MixChannel *ch = &local[c];
                if (!ch->active || !ch->pcm || ch->len_samples == 0) continue;

                int32_t s = ch->pcm[ch->pos++];
                if (ps.active && c == 0) {
                    s >>= 1; // Duck desk fan/ambient while Phone Guy talks
                }
                acc += (s * (int32_t)ch->gain_q8) >> 8;

                if (ch->pos >= ch->len_samples) {
                    if (ch->loop) {
                        ch->pos = 0;
                    } else {
                        ch->active = false;
                        ch->sfx = SFX_NONE;
                    }
                }
            }

            if (amb.active) {
                int32_t asmp = (adpcm_next_sample(&amb) * (int32_t)amb.gain_q8) >> 8;
                if (ps.active) asmp >>= 1;
                acc += asmp;
            }

            if (ps.active) {
                // Boost quiet Phone Guy speech (~3.5x) with soft-knee limiter against the loud ring
                int32_t psmp = (adpcm_next_sample(&ps) * 900) >> 8;
                if (!ps.active) s_phone_playing = false;
                if (psmp > 22000) psmp = 22000 + ((psmp - 22000) >> 2);
                else if (psmp < -22000) psmp = -22000 + ((psmp + 22000) >> 2);
                if (psmp > 32000) psmp = 32000;
                else if (psmp < -32000) psmp = -32000;
                acc += psmp;
            }

            if (acc > 32767) acc = 32767;
            else if (acc < -32767) acc = -32767;

            // Scale +-32767 to Q8 counts around PWM_CENTER (+/-260 counts @ 100% vol)
            int32_t cur_q8 = (acc * scale_q8) >> 7;
            int32_t mid_q8 = (prev_q8 + cur_q8) >> 1;
            prev_q8 = cur_q8;

            s_rb[(wr + (i * 2))     & RB_MASK] = quantize_duty(mid_q8, &err_q8);
            s_rb[(wr + (i * 2) + 1) & RB_MASK] = quantize_duty(cur_q8, &err_q8);
        }

        __asm__ __volatile__("memw" ::: "memory");
        s_rb_wr = wr + MIX_CHUNK_LEN * 2;

        taskENTER_CRITICAL(&s_mix_lock);
        for (int c = 0; c < MIX_CHANNELS; c++) {
            if (s_ch[c].active && s_ch[c].seq == local[c].seq) {
                s_ch[c].pos = local[c].pos;
                s_ch[c].active = local[c].active;
                s_ch[c].sfx = local[c].sfx;
            }
        }
        taskEXIT_CRITICAL(&s_mix_lock);
    }
}

void audio_init(void)
{
    memset(s_ch, 0, sizeof(s_ch));
    for (int i = 0; i < RB_SIZE; i++) {
        s_rb[i] = PWM_CENTER;
    }

    ledc_timer_config_t timer_cfg = {
        .speed_mode      = LEDC_LOW_SPEED_MODE,
        .duty_resolution = LEDC_TIMER_10_BIT,
        .timer_num       = LEDC_TIMER_0,
        .freq_hz         = PWM_CARRIER_HZ,
        .clk_cfg         = LEDC_USE_APB_CLK,
    };
    esp_err_t err = ledc_timer_config(&timer_cfg);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "ledc_timer_config failed: %s", esp_err_to_name(err));
        return;
    }

    ledc_channel_config_t chan_cfg = {
        .gpio_num   = AUDIO_PWM_OUT_PIN,
        .speed_mode = LEDC_LOW_SPEED_MODE,
        .channel    = LEDC_CHANNEL_0,
        .intr_type  = LEDC_INTR_DISABLE,
        .timer_sel  = LEDC_TIMER_0,
        .duty       = PWM_CENTER,
        .hpoint     = 0,
    };
    err = ledc_channel_config(&chan_cfg);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "ledc_channel_config failed: %s", esp_err_to_name(err));
        return;
    }

    gpio_set_drive_capability((gpio_num_t)AUDIO_PWM_OUT_PIN, GPIO_DRIVE_CAP_0);

    gptimer_config_t gpt_cfg = {
        .clk_src       = GPTIMER_CLK_SRC_DEFAULT,
        .direction     = GPTIMER_COUNT_UP,
        .resolution_hz = 16000000, // 16 MHz ticks -> 500 ticks = 32,000 Hz exact
    };
    err = gptimer_new_timer(&gpt_cfg, &s_timer);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "gptimer_new_timer failed: %s", esp_err_to_name(err));
        return;
    }

    gptimer_event_callbacks_t cbs = {
        .on_alarm = audio_timer_isr,
    };
    ESP_ERROR_CHECK(gptimer_register_event_callbacks(s_timer, &cbs, NULL));

    gptimer_alarm_config_t alarm_cfg = {
        .alarm_count = 500,
        .reload_count = 0,
        .flags.auto_reload_on_alarm = true,
    };
    ESP_ERROR_CHECK(gptimer_set_alarm_action(s_timer, &alarm_cfg));
    ESP_ERROR_CHECK(gptimer_enable(s_timer));

    s_assets_part = esp_partition_find_first(
        ESP_PARTITION_TYPE_DATA, (esp_partition_subtype_t)0x40, "assets");
    s_audio_ready = true;
    xTaskCreatePinnedToCore(audio_task, "fnaf_audio", 4096, NULL, 6, NULL, 0);
    ESP_ERROR_CHECK(gptimer_start(s_timer));

    ESP_LOGI(TAG, "LEDC PWM audio initialized (GPIO %d, %d Hz 10-bit carrier, 32 kHz ISR, vol %d%%)",
             AUDIO_PWM_OUT_PIN, PWM_CARRIER_HZ, s_volume_pct);
}

void audio_play(AudioSfx sfx)
{
    bool is_scare = (sfx == SFX_JUMPSCARE || sfx == SFX_JUMPSCARE_GF);
    audio_play_gain(sfx, is_scare ? 256 : 230);
}

void audio_play_gain(AudioSfx sfx, uint16_t gain_q8)
{
    if (!s_audio_ready || sfx == SFX_NONE) return;

    if (sfx == SFX_NOSE_HONK) {
        ESP_LOGI(TAG, "HONK! (Freddy's nose)");
    }

    const int16_t *pcm = NULL;
    uint32_t n = 0;
    if (!lookup_pcm(sfx, &pcm, &n)) {
        return;
    }

    bool is_scare = (sfx == SFX_JUMPSCARE || sfx == SFX_JUMPSCARE_GF);
    uint16_t gain = (gain_q8 > 256) ? 256 : gain_q8;

    taskENTER_CRITICAL(&s_mix_lock);
    if (is_scare) {
        for (int c = 0; c < MIX_CHANNELS; c++) {
            s_ch[c].active = false;
            s_ch[c].sfx = SFX_NONE;
        }
        s_amb_loop_asset = ASSET_COUNT;
        s_amb_oneshot_req = ASSET_COUNT;
        s_amb_req_dirty = true;
    }

    int target = -1;
    // Reuse channel if the same one-shot SFX is retriggered (e.g. rapid nose honk)
    for (int c = 2; c < MIX_CHANNELS; c++) {
        if (s_ch[c].active && s_ch[c].sfx == sfx) {
            target = c;
            break;
        }
    }
    if (target < 0) {
        for (int c = 2; c < MIX_CHANNELS; c++) {
            if (!s_ch[c].active) {
                target = c;
                break;
            }
        }
    }
    if (target < 0) {
        bool is_ui = (sfx == SFX_CAM_SWITCH || sfx == SFX_CAM_OPEN ||
                      sfx == SFX_CAM_CLOSE  || sfx == SFX_BUTTON_LOCKED);
        if (is_ui) {
            taskEXIT_CRITICAL(&s_mix_lock);
            return; // Never steal an active gameplay cue (Foxy run, Freddy laugh, etc.) for a UI blip
        }
        target = 2;
        for (int c = 3; c < MIX_CHANNELS; c++) {
            if ((int32_t)(s_ch[c].seq - s_ch[target].seq) < 0) {
                target = c;
            }
        }
    }

    s_ch[target].pcm = pcm;
    s_ch[target].len_samples = n;
    s_ch[target].pos = 0;
    s_ch[target].sfx = sfx;
    s_ch[target].gain_q8 = gain;
    s_ch[target].loop = false;
    s_ch[target].active = true;
    s_ch[target].seq = s_seq_counter++;
    taskEXIT_CRITICAL(&s_mix_lock);
}

void audio_sync_state(const RenderSnapshot *snap)
{
    if (!s_audio_ready || !snap) return;

    AudioSfx ch0_want = SFX_NONE;
    uint16_t ch0_gain = 0;
    AudioSfx ch1_want = SFX_NONE;
    uint16_t ch1_gain = 0;
    AssetID amb_want = ASSET_COUNT;
    uint16_t amb_gain = 0;

    if (snap->screen == STATE_TITLE || snap->screen == STATE_CUSTOM_NIGHT) {
        amb_want = ASSET_SND_TITLE_MUSIC;
        amb_gain = 135;
    } else if (snap->screen == STATE_NEWSPAPER) {
        amb_want = ASSET_SND_TITLE_MUSIC;
        amb_gain = 100;
    } else if (snap->screen == STATE_POWER_OUT) {
        if (snap->powerout_phase == 1) {
            amb_want = ASSET_SND_FREDDY_MUSIC;
            amb_gain = 210;
        }
    } else if (snap->screen == STATE_PAYCHECK) {
        amb_want = ASSET_SND_FREDDY_MUSIC;
        amb_gain = 195;
    } else if (snap->screen == STATE_GAME_OVER) {
        if (snap->state_elapsed_ms < 2200) {
            ch1_want = SFX_STATIC;
            ch1_gain = 150;
        }
    } else if (snap->screen == STATE_PLAYING) {
        ch0_want = SFX_FAN_LOOP;
        ch0_gain = snap->monitor_open ? 55 : 100;
        if (snap->monitor_open) {
            ch1_want = SFX_STATIC;
            ch1_gain = snap->cam_signal_lost ? 145 : 75;
        } else if (snap->left_light_on || snap->right_light_on) {
            ch1_want = SFX_LIGHT_HUM;
            ch1_gain = 110;
        }
        if (snap->freddy_in_kitchen) {
            amb_want = ASSET_SND_FREDDY_MUSIC;
            amb_gain = (snap->monitor_open && snap->current_cam == CAM_6) ? 145 : 55;
        } else {
            amb_want = snap->danger_ambience ? ASSET_STREAM_EERIE : ASSET_STREAM_AMBIENCE;
            amb_gain = snap->danger_ambience ? 105 : 95;
        }
    }

    set_loop_channel(0, ch0_want, ch0_gain);
    set_loop_channel(1, ch1_want, ch1_gain);
    audio_set_ambient_stream(amb_want, amb_want != ASSET_COUNT, amb_gain);
}

void audio_volume_step(int delta_pct)
{
    taskENTER_CRITICAL(&s_mix_lock);
    s_muted = false;
    int v = s_volume_pct + delta_pct;
    if (v < 0) v = 0;
    if (v > 100) v = 100;
    s_volume_pct = v;
    taskEXIT_CRITICAL(&s_mix_lock);
    ESP_LOGI(TAG, "Volume: %d%%", v);
}

void audio_toggle_mute(void)
{
    taskENTER_CRITICAL(&s_mix_lock);
    s_muted = !s_muted;
    bool m = s_muted;
    int v = s_volume_pct;
    taskEXIT_CRITICAL(&s_mix_lock);
    ESP_LOGI(TAG, "Audio %s (vol %d%%)", m ? "MUTED" : "UNMUTED", v);
}

int audio_get_volume_pct(void)
{
    taskENTER_CRITICAL(&s_mix_lock);
    int v = s_volume_pct;
    taskEXIT_CRITICAL(&s_mix_lock);
    return v;
}

bool audio_is_muted(void)
{
    taskENTER_CRITICAL(&s_mix_lock);
    bool m = s_muted;
    taskEXIT_CRITICAL(&s_mix_lock);
    return m;
}

void audio_start_phone_call(uint8_t night)
{
    if (!s_audio_ready || night < 1 || night > 5) return;
    const AssetSlot *slot = &g_assets[ASSET_PHONE_NIGHT1 + (night - 1)];
    if (!(slot->flags & ASSET_FLAG_ADPCM4) || slot->byte_size == 0) return;

    taskENTER_CRITICAL(&s_mix_lock);
    s_phone_stop_req = false;
    s_phone_req_night = night;
    s_phone_playing = true;
    taskEXIT_CRITICAL(&s_mix_lock);
}

void audio_stop_phone_call(void)
{
    taskENTER_CRITICAL(&s_mix_lock);
    bool was_active = s_phone_playing || s_phone_req_night != 0;
    if (was_active) {
        s_phone_req_night = 0;
        s_phone_stop_req = true;
        s_phone_playing = false;
    }
    taskEXIT_CRITICAL(&s_mix_lock);
    if (was_active) {
        ESP_LOGI(TAG, "Phone Guy muted");
    }
}

bool audio_is_phone_active(void)
{
    return s_phone_playing;
}

void audio_set_ambient_stream(AssetID asset_id, bool loop, uint16_t gain_q8)
{
    if (!s_audio_ready) return;
    if (asset_id < ASSET_COUNT) {
        const AssetSlot *slot = &g_assets[asset_id];
        if (!(slot->flags & ASSET_FLAG_ADPCM4) || slot->byte_size == 0) {
            asset_id = ASSET_COUNT;
        }
    }
    (void)loop;
    taskENTER_CRITICAL(&s_mix_lock);
    if (asset_id >= ASSET_COUNT) {
        if (s_amb_loop_asset != ASSET_COUNT || s_amb_oneshot_req != ASSET_COUNT) {
            s_amb_loop_asset = ASSET_COUNT;
            s_amb_loop_gain = 0;
            s_amb_oneshot_req = ASSET_COUNT;
            s_amb_req_dirty = true;
        }
    } else if (s_amb_loop_asset != asset_id || s_amb_loop_gain != gain_q8) {
        s_amb_loop_asset = asset_id;
        s_amb_loop_gain = gain_q8;
        s_amb_req_dirty = true;
    }
    taskEXIT_CRITICAL(&s_mix_lock);
}

void audio_play_ambient_oneshot(AssetID asset_id, uint16_t gain_q8)
{
    if (!s_audio_ready || asset_id >= ASSET_COUNT) return;
    const AssetSlot *slot = &g_assets[asset_id];
    if (!(slot->flags & ASSET_FLAG_ADPCM4) || slot->byte_size == 0) return;

    taskENTER_CRITICAL(&s_mix_lock);
    s_amb_oneshot_req = asset_id;
    s_amb_oneshot_gain = gain_q8;
    taskEXIT_CRITICAL(&s_mix_lock);
}

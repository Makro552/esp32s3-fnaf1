#include "fnaf_engine.h"
#include "audio.h"
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/portmacro.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "esp_log.h"
#include "nvs.h"

static const char *TAG = "fnaf";

// Exact 1:1 original FNaF 1 PC v1.132 timings (90 s for 12 AM + 5 x 89 s = 535 s = 8m 55s)
#define HOUR0_DURATION_US   (90LL * 1000000LL)
#define HOUR_DURATION_US    (89LL * 1000000LL)
#define FRAME_60HZ_US       16667LL
#define WARNING_US          (3300LL * 1000LL)
#define CREEPY_BOOT_US      (1100LL * 1000LL)
#define NEWSPAPER_US        (7500LL * 1000LL)
#define NIGHT_INTRO_US      (2800LL * 1000LL)
#define JUMPSCARE_US        (1600LL * 1000LL)
#define GAME_OVER_US        (6500LL * 1000LL)
#define WIN_6AM_US          (7800LL * 1000LL)
#define PAYCHECK_US         (13000LL * 1000LL)

// Movement opportunity intervals (exact Clickteam Fusion 2.5 FNaF 1 v1.132 timers)
#define BONNIE_TICK_US      4970000LL
#define CHICA_TICK_US       4980000LL
#define FREDDY_TICK_US      3020000LL
#define FOXY_TICK_US        5010000LL
#define FOXY_WAIT_US        25000000LL // 1500 frames @ 60 FPS before auto-sprint
#define FOXY_SPRINT_US      1667000LL  // 100 frames @ 60 FPS sprint duration
#define CAM_BLACKOUT_US     3000000LL  // Brief static blackout when animatronic moves on viewed cam
#define SKIP_MASK           (ACT_L_DOOR | ACT_L_LIGHT | ACT_MONITOR | ACT_R_LIGHT | ACT_R_DOOR | ACT_NOSE_HONK)

static portMUX_TYPE s_lock = portMUX_INITIALIZER_UNLOCKED;
static RenderSnapshot s_pub_snap;

typedef struct {
    RenderSnapshot pub; // Core 0 private working state, copied atomically to s_pub_snap

    // Base AI levels (0..20)
    uint8_t ai_freddy;
    uint8_t ai_bonnie;
    uint8_t ai_chica;
    uint8_t ai_foxy;

    // Exact integer power pool (starts at 999, displayed as floor(power_raw / 10)%)
    int32_t power_raw;
    int64_t next_power_tick_us;
    int64_t next_passive_drain_us;
    int64_t next_1s_tick_us;

    CamID last_cam;
    float pan_target;

    int64_t last_tick_us;
    int64_t state_enter_us;
    int64_t night_start_us;

    int64_t next_bonnie_us;
    int64_t next_chica_us;
    int64_t next_freddy_us;
    int64_t next_foxy_us;

    // Freddy 2-stage movement opportunity + (1000 - 100 * AI) frame countdown
    bool freddy_cd_active;
    int64_t freddy_cd_us;

    // Foxy lockout (50 + Random(1000) frames @ 60 FPS, decrements only while monitor down)
    int64_t foxy_lockout_us;
    int64_t foxy_wait_us;
    int64_t foxy_sprint_elapsed_us;
    uint8_t foxy_bang_count;

    // Camera signal loss when Bonnie/Chica moves on the viewed camera
    CamID cam_signal_lost_cam;
    int64_t cam_signal_lost_until_us;

    // Power outage exact 5s/5s/2s 1-in-5 RNG checks (max 20 s per phase)
    int64_t powerout_phase_enter_us;
    int64_t powerout_next_check_us;

    int64_t kitchen_sfx_us;
    int64_t golden_scare_us;
    int64_t static_decay_us;
    int64_t nose_honk_until_us;

    bool left_scare_played;
    bool right_scare_played;
    bool cheer_played;
    uint8_t office_mon_secs; // Bonnie/Chica force monitor down at 30 s while monitor is held up
    int64_t vol_osd_until_us;
    int64_t next_office_breath_us;
    int64_t next_circus_check_us;
    int64_t hallucination_until_us;
} EngineInternal;

static EngineInternal s_eng;

static uint32_t rng_range(uint32_t max_excl)
{
    if (max_excl == 0) return 0;
    return esp_random() % max_excl;
}

static void load_progress(void)
{
    s_eng.pub.saved_night = 1;
    s_eng.pub.stars = 0;
    s_eng.pub.night6_unlocked = false;
    s_eng.pub.custom_unlocked = false;
    s_eng.pub.custom_ai[0] = 1;
    s_eng.pub.custom_ai[1] = 3;
    s_eng.pub.custom_ai[2] = 3;
    s_eng.pub.custom_ai[3] = 2;

    nvs_handle_t h = 0;
    if (nvs_open("fnaf1", NVS_READONLY, &h) == ESP_OK) {
        uint8_t n = 1, st = 0, unl = 0;
        if (nvs_get_u8(h, "night", &n) == ESP_OK && n >= 1 && n <= 5) {
            s_eng.pub.saved_night = n;
        }
        if (nvs_get_u8(h, "stars", &st) == ESP_OK && st <= 3) {
            s_eng.pub.stars = st;
        }
        if (nvs_get_u8(h, "unlocks", &unl) == ESP_OK) {
            s_eng.pub.night6_unlocked = (unl & 0x01) != 0;
            s_eng.pub.custom_unlocked = (unl & 0x02) != 0;
        }
        uint32_t cai_packed = 0;
        if (nvs_get_u32(h, "cai", &cai_packed) == ESP_OK) {
            for (int i = 0; i < 4; i++) {
                uint8_t v = (uint8_t)((cai_packed >> (i * 8)) & 0xFFu);
                s_eng.pub.custom_ai[i] = (v <= 20) ? v : 20;
            }
        }
        nvs_close(h);
    }
}

static void save_progress(void)
{
    nvs_handle_t h = 0;
    if (nvs_open("fnaf1", NVS_READWRITE, &h) == ESP_OK) {
        uint8_t unl = (s_eng.pub.night6_unlocked ? 0x01 : 0) |
                      (s_eng.pub.custom_unlocked ? 0x02 : 0);
        uint32_t cai_packed = ((uint32_t)s_eng.pub.custom_ai[0]) |
                              ((uint32_t)s_eng.pub.custom_ai[1] << 8) |
                              ((uint32_t)s_eng.pub.custom_ai[2] << 16) |
                              ((uint32_t)s_eng.pub.custom_ai[3] << 24);
        nvs_set_u8(h, "night", s_eng.pub.saved_night);
        nvs_set_u8(h, "stars", s_eng.pub.stars);
        nvs_set_u8(h, "unlocks", unl);
        nvs_set_u32(h, "cai", cai_packed);
        nvs_commit(h);
        nvs_close(h);
    }
}

static void commit_night_victory(void)
{
    if (s_eng.pub.night < 5) {
        uint8_t next_night = (uint8_t)(s_eng.pub.night + 1);
        if (next_night > s_eng.pub.saved_night) {
            s_eng.pub.saved_night = next_night;
            save_progress();
        }
        return;
    }
    if (s_eng.pub.night == 5) {
        if (s_eng.pub.saved_night < 5) s_eng.pub.saved_night = 5;
        s_eng.pub.night6_unlocked = true;
        if (s_eng.pub.stars < 1) s_eng.pub.stars = 1;
    } else if (s_eng.pub.night == 6) {
        s_eng.pub.custom_unlocked = true;
        if (s_eng.pub.stars < 2) s_eng.pub.stars = 2;
    } else if (s_eng.pub.night >= 7) {
        if (s_eng.pub.custom_ai[0] == 20 && s_eng.pub.custom_ai[1] == 20 &&
            s_eng.pub.custom_ai[2] == 20 && s_eng.pub.custom_ai[3] == 20 &&
            s_eng.pub.stars < 3) {
            s_eng.pub.stars = 3;
        }
    }
    save_progress();
}

static int64_t passive_drain_interval_us(uint8_t night)
{
    if (night == 2) return 6000000LL;
    if (night == 3) return 5000000LL;
    if (night == 4) return 4000000LL;
    if (night >= 5) return 3000000LL;
    return 0; // Night 1 has no extra passive drain
}

static int64_t freddy_delay_us(uint8_t ai)
{
    int32_t frames = 1000 - 100 * (int32_t)ai;
    if (frames < 0) frames = 0;
    return (int64_t)frames * FRAME_60HZ_US;
}

static void load_night_ai(uint8_t night)
{
    // Exact FNaF 1 PC v1.132 initial AI levels for Nights 1..6 + Custom Night 7
    static const uint8_t tbl[6][4] = {
        // F,  B,  C,  Fx
        {  0,  0,  0,  0 }, // Night 1
        {  0,  3,  1,  1 }, // Night 2
        {  1,  0,  5,  2 }, // Night 3
        {  1,  2,  4,  6 }, // Night 4 (Freddy is 1 + Random(2) -> 1 or 2)
        {  3,  5,  7,  5 }, // Night 5
        {  4, 10, 12,  6 }, // Night 6
    };
    if (night >= 7) {
        s_eng.ai_freddy = s_eng.pub.custom_ai[0];
        s_eng.ai_bonnie = s_eng.pub.custom_ai[1];
        s_eng.ai_chica  = s_eng.pub.custom_ai[2];
        s_eng.ai_foxy   = s_eng.pub.custom_ai[3];
        return;
    }
    uint8_t idx = (night >= 1 && night <= 6) ? (night - 1) : 0;
    s_eng.ai_freddy = tbl[idx][0];
    if (night == 4) {
        s_eng.ai_freddy = (uint8_t)(1 + rng_range(2));
    }
    s_eng.ai_bonnie = tbl[idx][1];
    s_eng.ai_chica  = tbl[idx][2];
    s_eng.ai_foxy   = tbl[idx][3];
}

static void anchor_night_timers(int64_t now_us)
{
    s_eng.night_start_us = now_us;
    s_eng.next_power_tick_us = now_us + 1000000LL;
    int64_t p_int = passive_drain_interval_us(s_eng.pub.night);
    s_eng.next_passive_drain_us = (p_int > 0) ? (now_us + p_int) : 0;
    s_eng.next_1s_tick_us = now_us + 1000000LL;
    s_eng.next_bonnie_us = now_us + BONNIE_TICK_US;
    s_eng.next_chica_us  = now_us + CHICA_TICK_US;
    s_eng.next_freddy_us = now_us + FREDDY_TICK_US;
    s_eng.next_foxy_us   = now_us + FOXY_TICK_US;
    s_eng.next_circus_check_us = now_us + 30000000LL;
}

static void start_night(uint8_t night, int64_t now_us)
{
    uint8_t saved_night = s_eng.pub.saved_night;
    uint8_t stars = s_eng.pub.stars;
    bool n6 = s_eng.pub.night6_unlocked;
    bool cu = s_eng.pub.custom_unlocked;
    uint8_t cai[4];
    memcpy(cai, s_eng.pub.custom_ai, sizeof(cai));

    memset(&s_eng, 0, sizeof(s_eng));
    s_eng.pub.saved_night = saved_night ? saved_night : 1;
    s_eng.pub.stars = stars;
    s_eng.pub.night6_unlocked = n6;
    s_eng.pub.custom_unlocked = cu;
    memcpy(s_eng.pub.custom_ai, cai, sizeof(cai));

    s_eng.pub.screen = STATE_NIGHT_INTRO;
    s_eng.pub.night = night;
    s_eng.pub.hour = 0;
    s_eng.power_raw = 999;
    s_eng.pub.power = 99.9f;
    s_eng.pub.usage = 1;
    s_eng.pub.current_cam = CAM_1A;
    s_eng.last_cam = CAM_1A;

    s_eng.pub.bonnie_loc = LOC_CAM_1A;
    s_eng.pub.chica_loc  = LOC_CAM_1A;
    s_eng.pub.freddy_loc = LOC_CAM_1A;
    s_eng.pub.foxy_stage = 0;

    load_night_ai(night);

    s_eng.last_tick_us = now_us;
    s_eng.state_enter_us = now_us;
    anchor_night_timers(now_us + NIGHT_INTRO_US);
    s_eng.pub.static_burst = 190;
    audio_play(SFX_CAM_SWITCH);
    ESP_LOGI(TAG, "Starting Night %d (AI F=%u B=%u C=%u Fx=%u)",
             night, s_eng.ai_freddy, s_eng.ai_bonnie, s_eng.ai_chica, s_eng.ai_foxy);
}

static bool advance_night_clock(int64_t now_us)
{
    int64_t elapsed = now_us - s_eng.night_start_us;
    if (elapsed < 0) return false;

    uint8_t new_hour = 0;
    if (elapsed >= HOUR0_DURATION_US) {
        new_hour = (uint8_t)(1 + (elapsed - HOUR0_DURATION_US) / HOUR_DURATION_US);
    }
    if (new_hour != s_eng.pub.hour) {
        uint8_t prev = s_eng.pub.hour;
        s_eng.pub.hour = new_hour;
        for (uint8_t h = prev + 1; h <= new_hour && h <= 6; h++) {
            if (h == 2) {
                if (s_eng.ai_bonnie < 20) s_eng.ai_bonnie++;
            } else if (h == 3 || h == 4) {
                if (s_eng.ai_bonnie < 20) s_eng.ai_bonnie++;
                if (s_eng.ai_chica < 20)  s_eng.ai_chica++;
                if (s_eng.ai_foxy < 20)   s_eng.ai_foxy++;
            } else if (h >= 6) {
                s_eng.pub.screen = STATE_WIN_6AM;
                s_eng.pub.monitor_open = false;
                s_eng.pub.freddy_in_kitchen = false;
                s_eng.pub.cam_signal_lost = false;
                s_eng.pub.hallucination_frame = 0;
                s_eng.state_enter_us = now_us;
                s_eng.cheer_played = false;
                audio_stop_phone_call();
                commit_night_victory(); // Persist immediately (before chime & celebration)
                audio_play(SFX_6AM_CHIME);
                ESP_LOGI(TAG, "6 AM REACHED! Night %d cleared!", s_eng.pub.night);
                return true;
            }
        }
    }
    return false;
}

static void trigger_jumpscare(AnimatronicID who, int64_t now_us)
{
    s_eng.pub.screen = STATE_JUMPSCARE;
    s_eng.pub.killer = who;
    s_eng.pub.monitor_open = false;
    s_eng.pub.left_light_on = false;
    s_eng.pub.right_light_on = false;
    s_eng.pub.freddy_in_kitchen = false;
    s_eng.pub.cam_signal_lost = false;
    s_eng.pub.hallucination_frame = 0;
    s_eng.state_enter_us = now_us;
    audio_stop_phone_call();
    audio_play((who == ANIM_GOLDEN_FREDDY) ? SFX_JUMPSCARE_GF : SFX_JUMPSCARE);
    ESP_LOGW(TAG, "JUMPSCARE by animatronic %d!", who);
}

static void trigger_power_out(int64_t now_us)
{
    s_eng.pub.screen = STATE_POWER_OUT;
    s_eng.power_raw = 0;
    s_eng.pub.power = 0.0f;
    s_eng.pub.usage = 0;
    s_eng.pub.left_door_closed = false;
    s_eng.pub.right_door_closed = false;
    s_eng.pub.left_light_on = false;
    s_eng.pub.right_light_on = false;
    s_eng.pub.monitor_open = false;
    s_eng.pub.freddy_in_kitchen = false;
    s_eng.pub.cam_signal_lost = false;
    s_eng.pub.hallucination_frame = 0;
    s_eng.pub.powerout_phase = 0;
    s_eng.pub.freddy_glow_on = false;
    s_eng.state_enter_us = now_us;
    s_eng.powerout_phase_enter_us = now_us;
    s_eng.powerout_next_check_us = now_us + 5000000LL;
    audio_stop_phone_call();
    audio_play(SFX_POWER_OUT);
    ESP_LOGW(TAG, "POWER OUT!");
}

static void start_foxy_sprint(void)
{
    if (s_eng.pub.foxy_running) return;
    s_eng.pub.foxy_running = true;
    s_eng.pub.foxy_sprint_frame = 0;
    s_eng.foxy_sprint_elapsed_us = 0;
    audio_play(SFX_FOXY_RUN);
}

// Returns true if the attack ended STATE_PLAYING (jumpscare or immediate power out).
static bool resolve_foxy_attack(int64_t now_us)
{
    s_eng.pub.foxy_running = false;
    s_eng.pub.foxy_sprint_frame = 0;
    if (s_eng.pub.left_door_closed) {
        int32_t penalty = 10 + 50 * (int32_t)s_eng.foxy_bang_count;
        s_eng.power_raw -= penalty;
        if (s_eng.power_raw < 0) s_eng.power_raw = 0;
        s_eng.pub.power = (float)s_eng.power_raw * 0.1f;
        s_eng.foxy_bang_count++;
        s_eng.pub.foxy_stage = (uint8_t)rng_range(2);
        audio_play(SFX_FOXY_KNOCK);
        if (s_eng.power_raw <= 0) {
            trigger_power_out(now_us);
            return true;
        }
        return false;
    }
    trigger_jumpscare(ANIM_FOXY, now_us);
    return true;
}

static void roll_easter_egg(CamID cam)
{
    s_eng.pub.easter_egg_active = false;
    // Authentic rare atmospheric easter eggs (never hide animatronics; checked in fnaf_resolve_camera_asset)
    if (cam == CAM_1A || cam == CAM_1C || cam == CAM_4A || cam == CAM_5) {
        if (rng_range(50) == 0) {
            s_eng.pub.easter_egg_active = true;
            s_eng.pub.easter_egg_cam = cam;
        }
    }
}

static void on_camera_viewed(CamID cam)
{
    roll_easter_egg(cam);
    if (cam == CAM_2B && s_eng.pub.golden_freddy_poster &&
        !s_eng.pub.golden_freddy_office && s_eng.pub.bonnie_loc != LOC_CAM_2B) {
        s_eng.pub.golden_freddy_office = true;
        s_eng.golden_scare_us = 0;
        audio_play(SFX_GF_GIGGLE);
    }
    if (cam == CAM_1C && s_eng.pub.foxy_stage < 3 &&
        !s_eng.pub.freddy_in_kitchen && rng_range(12) == 0) {
        audio_play_ambient_oneshot(ASSET_STREAM_PIRATE_SONG, 145);
    }
    if (cam == CAM_2A && s_eng.pub.foxy_stage == 3 && !s_eng.pub.foxy_running) {
        // Seeing CAM 2A triggers Foxy sprint immediately
        start_foxy_sprint();
    }
}

static void bump_static_if_viewed(RoomLoc old_loc, RoomLoc new_loc, int64_t now_us)
{
    if (!s_eng.pub.monitor_open) return;
    RoomLoc cur = (RoomLoc)s_eng.pub.current_cam;
    if (old_loc == cur || new_loc == cur) {
        s_eng.pub.static_burst = 255;
        s_eng.cam_signal_lost_cam = s_eng.pub.current_cam;
        s_eng.cam_signal_lost_until_us = now_us + CAM_BLACKOUT_US;
    }
}

static void step_bonnie(int64_t now_us)
{
    if ((rng_range(20) + 1) > s_eng.ai_bonnie) return;

    RoomLoc prev = s_eng.pub.bonnie_loc;
    RoomLoc next = prev;

    // Exact CTF2.5 50/50 transition graph (never returns to CAM 1A)
    switch (prev) {
        case LOC_CAM_1A: next = (rng_range(2) == 0) ? LOC_CAM_1B : LOC_CAM_5; break;
        case LOC_CAM_5:  next = (rng_range(2) == 0) ? LOC_CAM_1B : LOC_CAM_2A; break;
        case LOC_CAM_1B: next = (rng_range(2) == 0) ? LOC_CAM_5  : LOC_CAM_2A; break;
        case LOC_CAM_2A: next = (rng_range(2) == 0) ? LOC_CAM_3  : LOC_CAM_2B; break;
        case LOC_CAM_3:  next = (rng_range(2) == 0) ? LOC_CAM_2A : LOC_LEFT_DOOR; break;
        case LOC_CAM_2B: next = (rng_range(2) == 0) ? LOC_CAM_3  : LOC_LEFT_DOOR; break;
        case LOC_LEFT_DOOR:
            if (s_eng.pub.left_door_closed) {
                next = LOC_CAM_1B; // Always retreats to Dining Area
            } else {
                next = LOC_OFFICE_INSIDE;
                s_eng.pub.left_locked = true;
                s_eng.pub.left_light_on = false;
            }
            break;
        default: break;
    }

    if (next != prev) {
        s_eng.pub.bonnie_loc = next;
        if (next != LOC_LEFT_DOOR) {
            s_eng.left_scare_played = false;
        }
        bump_static_if_viewed(prev, next, now_us);
        if (next != LOC_OFFICE_INSIDE) audio_play_gain(SFX_FOOTSTEPS, 150);
    }
}

static void step_chica(int64_t now_us)
{
    if ((rng_range(20) + 1) > s_eng.ai_chica) return;

    RoomLoc prev = s_eng.pub.chica_loc;
    RoomLoc next = prev;

    // Exact CTF2.5 50/50 transition graph (never returns to CAM 1A)
    switch (prev) {
        case LOC_CAM_1A: next = LOC_CAM_1B; break;
        case LOC_CAM_1B: next = (rng_range(2) == 0) ? LOC_CAM_7 : LOC_CAM_6; break;
        case LOC_CAM_7:  next = (rng_range(2) == 0) ? LOC_CAM_6 : LOC_CAM_4A; break;
        case LOC_CAM_6:  next = (rng_range(2) == 0) ? LOC_CAM_7 : LOC_CAM_4A; break;
        case LOC_CAM_4A: next = (rng_range(2) == 0) ? LOC_CAM_1B : LOC_CAM_4B; break;
        case LOC_CAM_4B: next = (rng_range(2) == 0) ? LOC_CAM_4A : LOC_RIGHT_DOOR; break;
        case LOC_RIGHT_DOOR:
            if (s_eng.pub.right_door_closed) {
                next = LOC_CAM_4A; // Always retreats to East Hall
            } else {
                next = LOC_OFFICE_INSIDE;
                s_eng.pub.right_locked = true;
                s_eng.pub.right_light_on = false;
            }
            break;
        default: break;
    }

    if (next != prev) {
        s_eng.pub.chica_loc = next;
        if (next != LOC_RIGHT_DOOR) {
            s_eng.right_scare_played = false;
        }
        bump_static_if_viewed(prev, next, now_us);
        if (next != LOC_OFFICE_INSIDE) audio_play_gain(SFX_FOOTSTEPS, 150);
    }
}

static void step_freddy_opportunity(void)
{
    if (s_eng.pub.freddy_loc == LOC_OFFICE_INSIDE || s_eng.freddy_cd_active) return;

    // Stage 1 (1A): cannot leave until both Bonnie and Chica have left
    if (s_eng.pub.freddy_loc == LOC_CAM_1A &&
        (s_eng.pub.bonnie_loc == LOC_CAM_1A || s_eng.pub.chica_loc == LOC_CAM_1A)) {
        return;
    }

    // Exact FNaF 1 v1.132: ANY open camera blocks Freddy's 3.02 s movement opportunity
    // (even at CAM 4B; once armed, switching to a non-4B cam triggers the move in tick_freddy_movement).
    if (s_eng.pub.monitor_open) return;

    if ((rng_range(20) + 1) <= s_eng.ai_freddy) {
        s_eng.freddy_cd_active = true;
        s_eng.freddy_cd_us = freddy_delay_us(s_eng.ai_freddy);
    }
}

static void tick_freddy_movement(int64_t dt_us, int64_t now_us)
{
    if (!s_eng.freddy_cd_active || s_eng.pub.freddy_loc == LOC_OFFICE_INSIDE) return;

    // Directly watching Freddy's camera resets & stalls his (1000 - 100 * AI) countdown
    if (s_eng.pub.monitor_open && (RoomLoc)s_eng.pub.current_cam == s_eng.pub.freddy_loc) {
        s_eng.freddy_cd_us = freddy_delay_us(s_eng.ai_freddy);
        return;
    }

    if (s_eng.freddy_cd_us > 0) {
        s_eng.freddy_cd_us -= dt_us;
        if (s_eng.freddy_cd_us > 0) return;
        s_eng.freddy_cd_us = 0;
    }

    RoomLoc prev = s_eng.pub.freddy_loc;
    RoomLoc next = prev;

    if (prev == LOC_CAM_4B) {
        // Exact FNaF 1 CAM 4B rule: only moves when monitor is UP on a DIFFERENT camera
        if (!s_eng.pub.monitor_open || s_eng.pub.current_cam == CAM_4B) return;
        next = s_eng.pub.right_door_closed ? LOC_CAM_4A : LOC_OFFICE_INSIDE;
    } else {
        // Rooms 1A..4A: only moves while monitor is DOWN
        if (s_eng.pub.monitor_open) return;
        switch (prev) {
            case LOC_CAM_1A: next = LOC_CAM_1B; break;
            case LOC_CAM_1B: next = LOC_CAM_7;  break;
            case LOC_CAM_7:  next = LOC_CAM_6;  break;
            case LOC_CAM_6:  next = LOC_CAM_4A; break;
            case LOC_CAM_4A: next = LOC_CAM_4B; break;
            default: break;
        }
    }

    s_eng.freddy_cd_active = false;
    if (next != prev) {
        s_eng.pub.freddy_loc = next;
        bump_static_if_viewed(prev, next, now_us);
        uint16_t laugh_gain = 0;
        switch (next) {
            case LOC_CAM_1B: laugh_gain = 100; break;
            case LOC_CAM_7:  laugh_gain = 125; break;
            case LOC_CAM_6:  laugh_gain = 150; break;
            case LOC_CAM_4A: laugh_gain = 185; break;
            case LOC_CAM_4B: laugh_gain = 235; break;
            default: break;
        }
        if (laugh_gain > 0) {
            audio_play_gain(SFX_FREDDY_LAUGH, laugh_gain);
        }
    }
}

static void step_foxy(void)
{
    if (s_eng.pub.foxy_running || s_eng.pub.foxy_stage >= 3) return;
    if (s_eng.pub.monitor_open) return; // Watching any camera stalls Foxy
    if (s_eng.foxy_lockout_us > 0) return;
    if ((rng_range(20) + 1) > s_eng.ai_foxy) return;

    s_eng.pub.foxy_stage++;
    if (s_eng.pub.foxy_stage == 3) {
        // Exact FNaF 1: 25 s (1500 frames) auto-sprint timer unless CAM 2A is viewed first
        s_eng.foxy_wait_us = FOXY_WAIT_US;
    }
}

static void handle_playing_input(int64_t now_us, const InputEvent *ev)
{
    if (ev->pressed & ACT_MUTE_CALL) {
        audio_stop_phone_call();
    }

    // Direct jump via CardKB keys 1..0/-
    if (ev->direct_cam >= 0 && ev->direct_cam < CAM_COUNT) {
        if (!s_eng.pub.monitor_open) {
            s_eng.pub.monitor_open = true;
            s_eng.pub.left_light_on = false;
            s_eng.pub.right_light_on = false;
            s_eng.office_mon_secs = 0;
            if (s_eng.pub.golden_freddy_office) {
                s_eng.pub.golden_freddy_office = false;
                s_eng.pub.golden_freddy_poster = false;
                s_eng.golden_scare_us = 0;
            }
            audio_play(SFX_CAM_OPEN);
        } else {
            audio_play(SFX_CAM_SWITCH);
        }
        s_eng.pub.current_cam = (CamID)ev->direct_cam;
        s_eng.last_cam = s_eng.pub.current_cam;
        s_eng.pub.static_burst = 190;
        on_camera_viewed(s_eng.pub.current_cam);
    }

    // Monitor toggle (middle button / Space / Enter)
    if (ev->pressed & ACT_MONITOR) {
        s_eng.pub.monitor_open = !s_eng.pub.monitor_open;
        if (s_eng.pub.monitor_open) {
            s_eng.pub.current_cam = s_eng.last_cam;
            s_eng.pub.left_light_on = false;
            s_eng.pub.right_light_on = false;
            s_eng.pub.static_burst = 210;
            s_eng.office_mon_secs = 0;
            // Looking at cameras banishes Golden Freddy
            if (s_eng.pub.golden_freddy_office) {
                s_eng.pub.golden_freddy_office = false;
                s_eng.pub.golden_freddy_poster = false;
                s_eng.golden_scare_us = 0;
            }
            on_camera_viewed(s_eng.pub.current_cam);
            audio_play(SFX_CAM_OPEN);
        } else {
            s_eng.last_cam = s_eng.pub.current_cam;
            // If Bonnie or Chica already slipped inside, dropping monitor kills you!
            if (s_eng.pub.bonnie_loc == LOC_OFFICE_INSIDE) {
                trigger_jumpscare(ANIM_BONNIE, now_us);
                return;
            }
            if (s_eng.pub.chica_loc == LOC_OFFICE_INSIDE) {
                trigger_jumpscare(ANIM_CHICA, now_us);
                return;
            }
            audio_play(SFX_CAM_CLOSE);
            if (s_eng.pub.golden_freddy_office) {
                s_eng.golden_scare_us = now_us + 5000000LL; // ~300 frames @ 60 FPS
                s_eng.hallucination_until_us = now_us + 950000LL;
                audio_play(SFX_ROBOTVOICE);
            }
            // Exact FNaF 1 Foxy camera-drop lockout: 50 + Random(1000) frames (0.83..17.48 s)
            s_eng.foxy_lockout_us = (50LL + (int64_t)rng_range(1000)) * FRAME_60HZ_US;
        }
    }

    if (s_eng.pub.monitor_open) {
        // Inside camera monitor:
        // L_LIGHT / R_LIGHT = previous / next camera
        // L_DOOR  / R_DOOR  = quick jump to CAM 1C (Pirate Cove) / CAM 4B (Freddy corner)
        int cam = (int)s_eng.pub.current_cam;
        bool switched = false;
        if (ev->pressed & ACT_L_LIGHT) {
            cam = (cam + CAM_COUNT - 1) % CAM_COUNT;
            switched = true;
        } else if (ev->pressed & ACT_R_LIGHT) {
            cam = (cam + 1) % CAM_COUNT;
            switched = true;
        } else if (ev->pressed & ACT_L_DOOR) {
            cam = CAM_1C;
            switched = true;
        } else if (ev->pressed & ACT_R_DOOR) {
            cam = CAM_4B;
            switched = true;
        }
        if (switched) {
            s_eng.pub.current_cam = (CamID)cam;
            s_eng.last_cam = s_eng.pub.current_cam;
            s_eng.pub.static_burst = 190;
            audio_play(SFX_CAM_SWITCH);
            on_camera_viewed(s_eng.pub.current_cam);
        }
    } else {
        // Inside Office:
        if (ev->pressed & ACT_L_DOOR) {
            s_eng.pan_target = -1.0f;
            if (s_eng.pub.left_locked) {
                audio_play(SFX_BUTTON_LOCKED);
            } else {
                s_eng.pub.left_door_closed = !s_eng.pub.left_door_closed;
                audio_play(SFX_DOOR_SLAM);
            }
        }
        if (ev->pressed & ACT_R_DOOR) {
            s_eng.pan_target = 1.0f;
            if (s_eng.pub.right_locked) {
                audio_play(SFX_BUTTON_LOCKED);
            } else {
                s_eng.pub.right_door_closed = !s_eng.pub.right_door_closed;
                audio_play(SFX_DOOR_SLAM);
            }
        }
        if (ev->pressed & ACT_L_LIGHT) {
            s_eng.pan_target = -1.0f;
            if (s_eng.pub.left_locked) {
                audio_play(SFX_BUTTON_LOCKED);
            } else {
                s_eng.pub.left_light_on = !s_eng.pub.left_light_on;
                if (s_eng.pub.left_light_on) {
                    s_eng.pub.right_light_on = false;
                    if (s_eng.pub.bonnie_loc == LOC_LEFT_DOOR && !s_eng.left_scare_played) {
                        s_eng.left_scare_played = true;
                        audio_play(SFX_WINDOW_SCARE);
                    }
                }
            }
        }
        if (ev->pressed & ACT_R_LIGHT) {
            s_eng.pan_target = 1.0f;
            if (s_eng.pub.right_locked) {
                audio_play(SFX_BUTTON_LOCKED);
            } else {
                s_eng.pub.right_light_on = !s_eng.pub.right_light_on;
                if (s_eng.pub.right_light_on) {
                    s_eng.pub.left_light_on = false;
                    if (s_eng.pub.chica_loc == LOC_RIGHT_DOOR && !s_eng.right_scare_played) {
                        s_eng.right_scare_played = true;
                        audio_play(SFX_WINDOW_SCARE);
                    }
                }
            }
        }
        if (ev->pressed & ACT_NOSE_HONK) {
            s_eng.pan_target = 0.0f;
            s_eng.nose_honk_until_us = now_us + 450000LL;
            audio_play(SFX_NOSE_HONK);
        }
    }
}

void fnaf_engine_init(void)
{
    memset(&s_eng, 0, sizeof(s_eng));
    load_progress();
    s_eng.pub.screen = STATE_WARNING;
    s_eng.pub.creepy_boot = (rng_range(100) == 0);
    s_eng.pub.night = s_eng.pub.saved_night;
    s_eng.pub.title_cursor = 0;
    s_eng.pub.power = 100.0f;
    s_eng.pub.usage = 1;
    s_eng.pub.current_cam = CAM_1A;
    s_eng.last_cam = CAM_1A;
    int64_t now_us = esp_timer_get_time();
    s_eng.last_tick_us = now_us;
    s_eng.state_enter_us = now_us;
    s_eng.pub.now_ms = now_us / 1000LL;
    taskENTER_CRITICAL(&s_lock);
    s_pub_snap = s_eng.pub;
    taskEXIT_CRITICAL(&s_lock);
    ESP_LOGI(TAG, "FNaF 1 engine initialized on Core %d (saved Night %u, %u star(s))",
             xPortGetCoreID(), s_eng.pub.saved_night, s_eng.pub.stars);
}

void fnaf_engine_tick(int64_t now_us, const InputEvent *ev)
{
    int64_t dt_us = (s_eng.last_tick_us == 0) ? 10000LL : (now_us - s_eng.last_tick_us);
    if (dt_us < 0) dt_us = 0;
    if (dt_us > 100000LL) dt_us = 100000LL;
    s_eng.last_tick_us = now_us;
    float dt_sec = (float)dt_us / 1000000.0f;

    s_eng.pub.now_ms = now_us / 1000LL;
    s_eng.pub.state_elapsed_ms = (now_us - s_eng.state_enter_us) / 1000LL;

    if (ev->pressed & ACT_VOL_DOWN) audio_volume_step(-10);
    if (ev->pressed & ACT_VOL_UP)   audio_volume_step(10);
    if (ev->pressed & ACT_MUTE)     audio_toggle_mute();
    if (ev->pressed & (ACT_VOL_DOWN | ACT_VOL_UP | ACT_MUTE)) {
        s_eng.vol_osd_until_us = now_us + 1800000LL;
    }

    // Decay static burst smoothly
    if (s_eng.pub.static_burst > 0 && now_us >= s_eng.static_decay_us) {
        s_eng.static_decay_us = now_us + 20000LL;
        int val = (int)s_eng.pub.static_burst - 12;
        s_eng.pub.static_burst = (val > 0) ? (uint8_t)val : 0;
    }

    switch (s_eng.pub.screen) {
        case STATE_WARNING: {
            if (s_eng.pub.creepy_boot) {
                if ((now_us - s_eng.state_enter_us) >= CREEPY_BOOT_US) {
                    s_eng.pub.creepy_boot = false;
                    s_eng.state_enter_us = now_us;
                }
            } else if (((now_us - s_eng.state_enter_us) >= WARNING_US) ||
                       ((now_us - s_eng.state_enter_us) >= 400000LL && (ev->pressed & SKIP_MASK) != 0)) {
                s_eng.pub.screen = STATE_TITLE;
                s_eng.state_enter_us = now_us;
            }
            break;
        }

        case STATE_TITLE: {
            uint8_t max_cursor = s_eng.pub.custom_unlocked ? 3 : (s_eng.pub.night6_unlocked ? 2 : 1);
            if (ev->pressed & ACT_NOSE_HONK) {
                audio_play(SFX_NOSE_HONK);
            }
            if (ev->pressed & ACT_L_LIGHT) {
                s_eng.pub.title_cursor = (uint8_t)((s_eng.pub.title_cursor + max_cursor) % (max_cursor + 1));
                audio_play(SFX_CAM_SWITCH);
            } else if (ev->pressed & ACT_R_LIGHT) {
                s_eng.pub.title_cursor = (uint8_t)((s_eng.pub.title_cursor + 1) % (max_cursor + 1));
                audio_play(SFX_CAM_SWITCH);
            } else if (ev->pressed & ACT_L_DOOR) {
#ifdef FNAF_DEMO_NIGHT_SELECT
                uint8_t maxn = 5;
#else
                uint8_t maxn = s_eng.pub.saved_night ? s_eng.pub.saved_night : 1;
#endif
                uint8_t next_n = (s_eng.pub.night <= 1) ? maxn : (uint8_t)(s_eng.pub.night - 1);
                if (next_n != s_eng.pub.night) {
                    s_eng.pub.night = next_n;
                    audio_play(SFX_CAM_SWITCH);
                }
                s_eng.pub.title_cursor = 1;
            } else if (ev->pressed & ACT_R_DOOR) {
#ifdef FNAF_DEMO_NIGHT_SELECT
                uint8_t maxn = 5;
#else
                uint8_t maxn = s_eng.pub.saved_night ? s_eng.pub.saved_night : 1;
#endif
                uint8_t next_n = (s_eng.pub.night >= maxn) ? 1 : (uint8_t)(s_eng.pub.night + 1);
                if (next_n != s_eng.pub.night) {
                    s_eng.pub.night = next_n;
                    audio_play(SFX_CAM_SWITCH);
                }
                s_eng.pub.title_cursor = 1;
            } else if (ev->pressed & ACT_MONITOR) {
                if (s_eng.pub.title_cursor == 0) {
                    s_eng.pub.screen = STATE_NEWSPAPER;
                    s_eng.state_enter_us = now_us;
                } else if (s_eng.pub.title_cursor == 1) {
                    start_night(s_eng.pub.night, now_us);
                } else if (s_eng.pub.title_cursor == 2) {
                    start_night(6, now_us);
                } else {
                    s_eng.pub.screen = STATE_CUSTOM_NIGHT;
                    s_eng.pub.custom_cursor = 0;
                    s_eng.state_enter_us = now_us;
                }
            }
            break;
        }

        case STATE_NEWSPAPER: {
            if (((now_us - s_eng.state_enter_us) >= NEWSPAPER_US) ||
                ((now_us - s_eng.state_enter_us) >= 700000LL && (ev->pressed & SKIP_MASK) != 0)) {
                s_eng.pub.saved_night = 1; // New Game resets saved night (stars & unlocks remain)
                save_progress();
                start_night(1, now_us);
            }
            break;
        }

        case STATE_CUSTOM_NIGHT: {
            if (ev->pressed & ACT_L_DOOR) {
                s_eng.pub.custom_cursor = (uint8_t)((s_eng.pub.custom_cursor + 4) % 5);
                audio_play(SFX_CAM_SWITCH);
            } else if (ev->pressed & ACT_R_DOOR) {
                s_eng.pub.custom_cursor = (uint8_t)((s_eng.pub.custom_cursor + 1) % 5);
                audio_play(SFX_CAM_SWITCH);
            } else if (ev->pressed & ACT_L_LIGHT) {
                if (s_eng.pub.custom_cursor < 4 && s_eng.pub.custom_ai[s_eng.pub.custom_cursor] > 0) {
                    s_eng.pub.custom_ai[s_eng.pub.custom_cursor]--;
                    audio_play(SFX_CAM_SWITCH);
                }
            } else if (ev->pressed & ACT_R_LIGHT) {
                if (s_eng.pub.custom_cursor < 4 && s_eng.pub.custom_ai[s_eng.pub.custom_cursor] < 20) {
                    s_eng.pub.custom_ai[s_eng.pub.custom_cursor]++;
                    audio_play(SFX_CAM_SWITCH);
                }
            } else if (ev->pressed & ACT_MUTE_CALL) {
                s_eng.pub.screen = STATE_TITLE;
                s_eng.state_enter_us = now_us;
            } else if (ev->pressed & ACT_MONITOR) {
                if (s_eng.pub.custom_cursor == 4) {
                    if (s_eng.pub.custom_ai[0] == 1 && s_eng.pub.custom_ai[1] == 9 &&
                        s_eng.pub.custom_ai[2] == 8 && s_eng.pub.custom_ai[3] == 7) {
                        trigger_jumpscare(ANIM_GOLDEN_FREDDY, now_us);
                    } else {
                        save_progress();
                        start_night(7, now_us);
                    }
                } else {
                    s_eng.pub.custom_cursor = 4;
                    audio_play(SFX_CAM_SWITCH);
                }
            }
            break;
        }

        case STATE_NIGHT_INTRO: {
            if ((now_us - s_eng.state_enter_us) >= NIGHT_INTRO_US) {
                s_eng.pub.screen = STATE_PLAYING;
                s_eng.state_enter_us = now_us;
                anchor_night_timers(now_us);
                if (s_eng.pub.night <= 5) {
                    audio_start_phone_call(s_eng.pub.night);
                }
            }
            break;
        }

        case STATE_PLAYING: {
            handle_playing_input(now_us, ev);
            if (s_eng.pub.screen != STATE_PLAYING) break;
            s_eng.pub.nose_honked = (now_us < s_eng.nose_honk_until_us);

            // Animate doors, monitor shutter, and office pan smoothly
            float target_ld = s_eng.pub.left_door_closed ? 1.0f : 0.0f;
            float target_rd = s_eng.pub.right_door_closed ? 1.0f : 0.0f;
            float door_step = dt_sec * 6.5f;
            if (s_eng.pub.left_door_pos < target_ld) {
                s_eng.pub.left_door_pos += door_step;
                if (s_eng.pub.left_door_pos > 1.0f) s_eng.pub.left_door_pos = 1.0f;
            } else if (s_eng.pub.left_door_pos > target_ld) {
                s_eng.pub.left_door_pos -= door_step;
                if (s_eng.pub.left_door_pos < 0.0f) s_eng.pub.left_door_pos = 0.0f;
            }

            if (s_eng.pub.right_door_pos < target_rd) {
                s_eng.pub.right_door_pos += door_step;
                if (s_eng.pub.right_door_pos > 1.0f) s_eng.pub.right_door_pos = 1.0f;
            } else if (s_eng.pub.right_door_pos > target_rd) {
                s_eng.pub.right_door_pos -= door_step;
                if (s_eng.pub.right_door_pos < 0.0f) s_eng.pub.right_door_pos = 0.0f;
            }

            float mon_target = s_eng.pub.monitor_open ? 1.0f : 0.0f;
            float mon_step = dt_sec * 7.0f;
            if (s_eng.pub.monitor_anim < mon_target) {
                s_eng.pub.monitor_anim += mon_step;
                if (s_eng.pub.monitor_anim > 1.0f) s_eng.pub.monitor_anim = 1.0f;
            } else if (s_eng.pub.monitor_anim > mon_target) {
                s_eng.pub.monitor_anim -= mon_step;
                if (s_eng.pub.monitor_anim < 0.0f) s_eng.pub.monitor_anim = 0.0f;
            }

            s_eng.pub.office_pan += (s_eng.pan_target - s_eng.pub.office_pan) * (dt_sec * 6.0f);

            // Hour progression & authentic mid-night AI bumps
            if (advance_night_clock(now_us)) break;

            // Usage calculation (1..4 normally, since monitor turns off door lights)
            uint8_t usage = 1;
            if (s_eng.pub.left_door_closed)  usage++;
            if (s_eng.pub.right_door_closed) usage++;
            if (s_eng.pub.left_light_on || s_eng.pub.right_light_on) usage++;
            if (s_eng.pub.monitor_open)      usage++;
            s_eng.pub.usage = usage;

            // Exact 999 integer power drain: -usage every 1 s + passive night drain (-1 every 6/5/4/3 s)
            if (now_us >= s_eng.next_power_tick_us) {
                s_eng.next_power_tick_us += 1000000LL;
                s_eng.power_raw -= (int32_t)usage;
            }
            if (s_eng.next_passive_drain_us > 0 && now_us >= s_eng.next_passive_drain_us) {
                s_eng.next_passive_drain_us += passive_drain_interval_us(s_eng.pub.night);
                s_eng.power_raw -= 1;
            }
            if (s_eng.power_raw <= 0) {
                trigger_power_out(now_us);
                break;
            }
            s_eng.pub.power = (float)s_eng.power_raw * 0.1f;

            // Subtle authentic hall light flicker
            s_eng.pub.light_flicker_off =
                ((s_eng.pub.left_light_on || s_eng.pub.right_light_on) &&
                 ((((uint32_t)(now_us / 45000LL) * 2654435761u) >> 24) < 38));

            // Camera signal blackout on the affected camera
            s_eng.pub.cam_signal_lost =
                (s_eng.pub.monitor_open &&
                 s_eng.pub.current_cam == s_eng.cam_signal_lost_cam &&
                 now_us < s_eng.cam_signal_lost_until_us);

            // Foxy lockout decrements only while monitor is down
            if (!s_eng.pub.monitor_open && s_eng.foxy_lockout_us > 0) {
                s_eng.foxy_lockout_us -= dt_us;
                if (s_eng.foxy_lockout_us < 0) s_eng.foxy_lockout_us = 0;
            }

            // AI movement opportunity ticks
            if (now_us >= s_eng.next_bonnie_us) {
                s_eng.next_bonnie_us += BONNIE_TICK_US;
                step_bonnie(now_us);
            }
            if (now_us >= s_eng.next_chica_us) {
                s_eng.next_chica_us += CHICA_TICK_US;
                step_chica(now_us);
            }
            if (now_us >= s_eng.next_freddy_us) {
                s_eng.next_freddy_us += FREDDY_TICK_US;
                step_freddy_opportunity();
            }
            tick_freddy_movement(dt_us, now_us);
            if (now_us >= s_eng.next_foxy_us) {
                s_eng.next_foxy_us += FOXY_TICK_US;
                step_foxy();
            }

            // Freddy in Kitchen plays Toreador March (handled in audio_sync_state)
            s_eng.pub.freddy_in_kitchen = (s_eng.pub.freddy_loc == LOC_CAM_6);

            // Chica in Kitchen bangs pots (audible from office at low gain, louder on CAM 6)
            if (s_eng.pub.chica_loc == LOC_CAM_6 && now_us >= s_eng.kitchen_sfx_us) {
                s_eng.kitchen_sfx_us = now_us + 3500000LL + (int64_t)rng_range(2000) * 1000LL;
                uint16_t kgain = (s_eng.pub.monitor_open && s_eng.pub.current_cam == CAM_6) ? 215 : 85;
                audio_play_gain(SFX_KITCHEN_POTS, kgain);
            }

            // Foxy 25 s auto-attack timer (immediate strike if CAM 2A was never viewed) & 1.67 s sprint
            if (s_eng.pub.foxy_stage == 3) {
                if (!s_eng.pub.foxy_running) {
                    s_eng.foxy_wait_us -= dt_us;
                    if (s_eng.foxy_wait_us <= 0) {
                        if (resolve_foxy_attack(now_us)) break;
                    }
                } else {
                    s_eng.foxy_sprint_elapsed_us += dt_us;
                    uint8_t sf = (uint8_t)((s_eng.foxy_sprint_elapsed_us * 6LL) / FOXY_SPRINT_US);
                    s_eng.pub.foxy_sprint_frame = (sf < 6) ? sf : 5;
                    if (s_eng.foxy_sprint_elapsed_us >= FOXY_SPRINT_US) {
                        if (resolve_foxy_attack(now_us)) break;
                    }
                }
            }

            // Exact 1.0 s tick: Freddy office 1/4 attack, Bonnie/Chica 30 s forced monitor drop, GF poster
            if (now_us >= s_eng.next_1s_tick_us) {
                s_eng.next_1s_tick_us += 1000000LL;

                if (s_eng.pub.freddy_loc == LOC_OFFICE_INSIDE && !s_eng.pub.monitor_open) {
                    if (rng_range(4) == 0) {
                        trigger_jumpscare(ANIM_FREDDY, now_us);
                        break;
                    }
                }

                bool bc_inside = (s_eng.pub.bonnie_loc == LOC_OFFICE_INSIDE ||
                                  s_eng.pub.chica_loc == LOC_OFFICE_INSIDE);
                if (bc_inside && s_eng.pub.monitor_open) {
                    s_eng.office_mon_secs++;
                    if (s_eng.office_mon_secs >= 30) {
                        AnimatronicID killer = (s_eng.pub.bonnie_loc == LOC_OFFICE_INSIDE)
                            ? ANIM_BONNIE : ANIM_CHICA;
                        trigger_jumpscare(killer, now_us);
                        break;
                    }
                }

                if (!(s_eng.pub.monitor_open && s_eng.pub.current_cam == CAM_2B) &&
                    s_eng.pub.bonnie_loc != LOC_CAM_2B) {
                    // Exact FNaF 1 v1.132: rerolled every 1 s when not viewing CAM 2B (does not latch permanently)
                    s_eng.pub.golden_freddy_poster = ((esp_random() & 0x7FFFu) == 0);
                }

                // Exact FNaF 1 v1.132 hallucinations: 1-in-1000 every 1.0 s
                if (s_eng.hallucination_until_us == 0 && rng_range(1000) == 0) {
                    s_eng.hallucination_until_us = now_us + 1150000LL;
                    audio_play(SFX_ROBOTVOICE);
                }
            }

            // Golden Freddy timer
            if (s_eng.pub.golden_freddy_office && !s_eng.pub.monitor_open &&
                s_eng.golden_scare_us > 0 && now_us >= s_eng.golden_scare_us) {
                trigger_jumpscare(ANIM_GOLDEN_FREDDY, now_us);
                break;
            }

            // Danger tension ambience when animatronics are right outside or inside
            s_eng.pub.danger_ambience =
                (s_eng.pub.bonnie_loc == LOC_LEFT_DOOR || s_eng.pub.chica_loc == LOC_RIGHT_DOOR ||
                 s_eng.pub.bonnie_loc == LOC_OFFICE_INSIDE || s_eng.pub.chica_loc == LOC_OFFICE_INSIDE ||
                 s_eng.pub.freddy_loc == LOC_CAM_4B || s_eng.pub.freddy_loc == LOC_OFFICE_INSIDE);

            // Creepy breathing / robotic garble while Bonnie or Chica is inside the office & monitor is up
            if ((s_eng.pub.bonnie_loc == LOC_OFFICE_INSIDE || s_eng.pub.chica_loc == LOC_OFFICE_INSIDE) &&
                s_eng.pub.monitor_open) {
                if (now_us >= s_eng.next_office_breath_us) {
                    s_eng.next_office_breath_us = now_us + 3500000LL + (int64_t)rng_range(2000) * 1000LL;
                    audio_play((rng_range(3) == 0) ? SFX_GARBLE : SFX_BREATH);
                }
            }

            // Rare circus melody check every 30 s (do not preempt Freddy's Kitchen Toreador March)
            if (now_us >= s_eng.next_circus_check_us) {
                s_eng.next_circus_check_us = now_us + 30000000LL;
                if (!s_eng.pub.freddy_in_kitchen && rng_range(20) == 0) {
                    audio_play_ambient_oneshot(ASSET_STREAM_CIRCUS, 125);
                }
            }

            if (s_eng.hallucination_until_us > 0) {
                if (now_us >= s_eng.hallucination_until_us) {
                    s_eng.hallucination_until_us = 0;
                    s_eng.pub.hallucination_frame = 0;
                } else {
                    static const uint8_t hpat[8] = { 1, 0, 2, 4, 3, 0, 4, 1 };
                    s_eng.pub.hallucination_frame = hpat[(uint32_t)(now_us / 55000LL) & 7];
                }
            }
            break;
        }

        case STATE_POWER_OUT: {
            // Exact FNaF 1: 6 AM can still save you during a power outage!
            if (advance_night_clock(now_us)) break;

            int64_t phase_elapsed = now_us - s_eng.powerout_phase_enter_us;
            if (s_eng.pub.powerout_phase == 0) {
                if (phase_elapsed >= 20000000LL ||
                    (now_us >= s_eng.powerout_next_check_us && rng_range(5) == 0)) {
                    s_eng.pub.powerout_phase = 1;
                    s_eng.powerout_phase_enter_us = now_us;
                    s_eng.powerout_next_check_us = now_us + 5000000LL;
                } else if (now_us >= s_eng.powerout_next_check_us) {
                    s_eng.powerout_next_check_us += 5000000LL;
                }
            } else if (s_eng.pub.powerout_phase == 1) {
                s_eng.pub.freddy_glow_on = ((now_us / 110000LL) % 3) != 0;
                if (phase_elapsed >= 20000000LL ||
                    (now_us >= s_eng.powerout_next_check_us && rng_range(5) == 0)) {
                    s_eng.pub.powerout_phase = 2;
                    s_eng.pub.freddy_glow_on = false;
                    s_eng.powerout_phase_enter_us = now_us;
                    s_eng.powerout_next_check_us = now_us + 2000000LL;
                } else if (now_us >= s_eng.powerout_next_check_us) {
                    s_eng.powerout_next_check_us += 5000000LL;
                }
            } else if (s_eng.pub.powerout_phase == 2) {
                if (phase_elapsed >= 20000000LL ||
                    (now_us >= s_eng.powerout_next_check_us && rng_range(5) == 0)) {
                    trigger_jumpscare(ANIM_FREDDY, now_us);
                } else if (now_us >= s_eng.powerout_next_check_us) {
                    s_eng.powerout_next_check_us += 2000000LL;
                }
            }
            break;
        }

        case STATE_JUMPSCARE: {
            if ((now_us - s_eng.state_enter_us) >= JUMPSCARE_US) {
                s_eng.pub.screen = STATE_GAME_OVER;
                s_eng.state_enter_us = now_us;
                s_eng.pub.static_burst = 255;
            }
            break;
        }

        case STATE_GAME_OVER: {
            if (((now_us - s_eng.state_enter_us) >= GAME_OVER_US) ||
                ((now_us - s_eng.state_enter_us) > 2800000LL && (ev->pressed & SKIP_MASK) != 0)) {
                s_eng.pub.screen = STATE_TITLE;
                s_eng.pub.night = s_eng.pub.saved_night;
                s_eng.state_enter_us = now_us;
                audio_stop_phone_call();
            }
            break;
        }

        case STATE_WIN_6AM: {
            if (!s_eng.cheer_played && (now_us - s_eng.state_enter_us) >= 3400000LL) {
                s_eng.cheer_played = true;
                audio_play(SFX_CHEER_6AM);
            }
            if (((now_us - s_eng.state_enter_us) >= WIN_6AM_US) ||
                ((now_us - s_eng.state_enter_us) > 4500000LL && (ev->pressed & SKIP_MASK) != 0)) {
                audio_stop_phone_call();
                if (s_eng.pub.night < 5) {
                    start_night((uint8_t)(s_eng.pub.night + 1), now_us);
                } else {
                    s_eng.pub.screen = STATE_PAYCHECK;
                    s_eng.state_enter_us = now_us;
                }
            }
            break;
        }

        case STATE_PAYCHECK: {
            if (((now_us - s_eng.state_enter_us) >= PAYCHECK_US) ||
                ((now_us - s_eng.state_enter_us) >= 2000000LL && (ev->pressed & SKIP_MASK) != 0)) {
                s_eng.pub.night = s_eng.pub.saved_night;
                s_eng.pub.screen = STATE_TITLE;
                s_eng.state_enter_us = now_us;
            }
            break;
        }
    }

    s_eng.pub.phone_active = audio_is_phone_active();
    s_eng.pub.volume_pct = (uint8_t)audio_get_volume_pct();
    s_eng.pub.audio_muted = audio_is_muted();
    s_eng.pub.show_vol_osd = (now_us < s_eng.vol_osd_until_us);
    taskENTER_CRITICAL(&s_lock);
    s_pub_snap = s_eng.pub;
    taskEXIT_CRITICAL(&s_lock);
    audio_sync_state(&s_eng.pub);
}

void fnaf_engine_get_snapshot(RenderSnapshot *out_snap)
{
    taskENTER_CRITICAL(&s_lock);
    *out_snap = s_pub_snap;
    taskEXIT_CRITICAL(&s_lock);
}

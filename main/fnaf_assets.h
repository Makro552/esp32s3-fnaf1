#pragma once
#include <stdint.h>
#include <stdbool.h>
#include "lcd.h"

#define ASSET_COLORKEY_BE   RGB565_BE(255, 0, 255)
#define ASSET_FLAG_COLORKEY 0x0001u
#define ASSET_FLAG_GRAY8    0x0002u
#define ASSET_FLAG_PCM16    0x0004u
#define ASSET_FLAG_ADPCM4   0x0008u

typedef enum {
    CAM_1A = 0, // Show Stage
    CAM_1B,     // Dining Area
    CAM_1C,     // Pirate Cove
    CAM_2A,     // West Hall
    CAM_2B,     // West Hall Corner
    CAM_3,      // Supply Closet
    CAM_4A,     // East Hall
    CAM_4B,     // East Hall Corner
    CAM_5,      // Backstage
    CAM_6,      // Kitchen (Audio Only)
    CAM_7,      // Restrooms
    CAM_COUNT
} CamID;

typedef enum {
    ANIM_NONE = 0,
    ANIM_BONNIE,
    ANIM_CHICA,
    ANIM_FREDDY,
    ANIM_FOXY,
    ANIM_GOLDEN_FREDDY
} AnimatronicID;

typedef enum {
    LOC_CAM_1A = 0,
    LOC_CAM_1B,
    LOC_CAM_1C,
    LOC_CAM_2A,
    LOC_CAM_2B,
    LOC_CAM_3,
    LOC_CAM_4A,
    LOC_CAM_4B,
    LOC_CAM_5,
    LOC_CAM_6,
    LOC_CAM_7,
    LOC_LEFT_DOOR,
    LOC_RIGHT_DOOR,
    LOC_OFFICE_INSIDE
} RoomLoc;

typedef enum {
    STATE_WARNING = 0,
    STATE_TITLE,
    STATE_NEWSPAPER,
    STATE_NIGHT_INTRO,
    STATE_CUSTOM_NIGHT,
    STATE_PLAYING,
    STATE_POWER_OUT,
    STATE_JUMPSCARE,
    STATE_GAME_OVER,
    STATE_WIN_6AM,
    STATE_PAYCHECK
} GameScreenState;

typedef struct {
    const char *code;
    const char *name;
    uint8_t map_x; // Mini-map dot coordinate (0..28)
    uint8_t map_y; // Mini-map dot coordinate (0..22)
} CamInfo;

// Exact IDs matching tools/pack_assets.py (0..178; ID 119 CAM6 is procedural)
typedef enum {
    ASSET_TITLE_0 = 0,
    ASSET_TITLE_1,
    ASSET_TITLE_2,
    ASSET_TITLE_3,

    ASSET_GAME_OVER = 4,

    ASSET_MON_FLIP_0 = 5,
    ASSET_MON_FLIP_1,
    ASSET_MON_FLIP_2,
    ASSET_MON_FLIP_3,
    ASSET_MON_FLIP_4,

    ASSET_OFFICE_DARK = 10,
    ASSET_OFFICE_LEFT_EMPTY,
    ASSET_OFFICE_LEFT_BONNIE,
    ASSET_OFFICE_RIGHT_EMPTY,
    ASSET_OFFICE_RIGHT_CHICA,
    ASSET_OFFICE_POWER_OUT,
    ASSET_OFFICE_POWER_OUT_FREDDY,
    ASSET_OFFICE_GOLDEN_FREDDY,

    ASSET_LDOOR_0 = 18,
    ASSET_LDOOR_1,
    ASSET_LDOOR_2,
    ASSET_LDOOR_3,
    ASSET_LDOOR_4,
    ASSET_LDOOR_5,

    ASSET_RDOOR_0 = 24,
    ASSET_RDOOR_1,
    ASSET_RDOOR_2,
    ASSET_RDOOR_3,
    ASSET_RDOOR_4,
    ASSET_RDOOR_5,

    ASSET_CAM1A_NONE = 30,
    ASSET_CAM1A_F,
    ASSET_CAM1A_FB,
    ASSET_CAM1A_FC,
    ASSET_CAM1A_FBC,
    ASSET_CAM1A_EASTER_STARE,
    ASSET_CAM1A_F_STARE,

    ASSET_CAM1B_EMPTY = 37,
    ASSET_CAM1B_BONNIE,
    ASSET_CAM1B_CHICA,
    ASSET_CAM1B_FREDDY,

    ASSET_CAM1C_STAGE0 = 41,
    ASSET_CAM1C_STAGE1,
    ASSET_CAM1C_STAGE2,
    ASSET_CAM1C_EMPTY,
    ASSET_CAM1C_EASTER_ITS_ME,

    ASSET_CAM2A_EMPTY = 46,
    ASSET_CAM2A_BONNIE,
    ASSET_CAM2A_FOXY_0,
    ASSET_CAM2A_FOXY_1,
    ASSET_CAM2A_FOXY_2,
    ASSET_CAM2A_FOXY_3,
    ASSET_CAM2A_FOXY_4,
    ASSET_CAM2A_FOXY_5,

    ASSET_CAM2B_EMPTY = 54,
    ASSET_CAM2B_BONNIE,
    ASSET_CAM2B_EASTER_GF,

    ASSET_CAM3_EMPTY = 57,
    ASSET_CAM3_BONNIE,

    ASSET_CAM4A_EMPTY = 59,
    ASSET_CAM4A_CHICA,
    ASSET_CAM4A_FREDDY,
    ASSET_CAM4A_EASTER_CRY,

    ASSET_CAM4B_EMPTY = 63,
    ASSET_CAM4B_CHICA,
    ASSET_CAM4B_FREDDY,

    ASSET_CAM5_EMPTY = 66,
    ASSET_CAM5_BONNIE,
    ASSET_CAM5_EASTER_STARE,

    ASSET_CAM7_EMPTY = 69,
    ASSET_CAM7_CHICA,
    ASSET_CAM7_FREDDY,

    ASSET_JS_BONNIE_0 = 72,
    ASSET_JS_BONNIE_1,
    ASSET_JS_BONNIE_2,
    ASSET_JS_BONNIE_3,
    ASSET_JS_BONNIE_4,
    ASSET_JS_BONNIE_5,
    ASSET_JS_BONNIE_6,

    ASSET_JS_CHICA_0 = 79,
    ASSET_JS_CHICA_1,
    ASSET_JS_CHICA_2,
    ASSET_JS_CHICA_3,
    ASSET_JS_CHICA_4,
    ASSET_JS_CHICA_5,
    ASSET_JS_CHICA_6,

    ASSET_JS_FREDDY_0 = 86,
    ASSET_JS_FREDDY_1,
    ASSET_JS_FREDDY_2,
    ASSET_JS_FREDDY_3,
    ASSET_JS_FREDDY_4,
    ASSET_JS_FREDDY_5,
    ASSET_JS_FREDDY_6,

    ASSET_JS_FOXY_0 = 93,
    ASSET_JS_FOXY_1,
    ASSET_JS_FOXY_2,
    ASSET_JS_FOXY_3,
    ASSET_JS_FOXY_4,
    ASSET_JS_FOXY_5,
    ASSET_JS_FOXY_6,

    ASSET_JS_PO_FREDDY_0 = 100,
    ASSET_JS_PO_FREDDY_1,
    ASSET_JS_PO_FREDDY_2,
    ASSET_JS_PO_FREDDY_3,
    ASSET_JS_PO_FREDDY_4,
    ASSET_JS_PO_FREDDY_5,
    ASSET_JS_PO_FREDDY_6,

    ASSET_JS_GOLDEN = 107,

    ASSET_STATIC_0 = 108,
    ASSET_STATIC_1,
    ASSET_STATIC_2,
    ASSET_STATIC_3,
    ASSET_STATIC_4,
    ASSET_STATIC_5,
    ASSET_STATIC_6,
    ASSET_STATIC_7,

    ASSET_FAN_0 = 116,
    ASSET_FAN_1,
    ASSET_FAN_2,

    ASSET_CAM6_AUDIO_ONLY = 119,

    // 120..141: Original FNaF 1 sounds (16 kHz mono signed PCM16)
    ASSET_SND_DOOR_SLAM = 120,
    ASSET_SND_LIGHT_HUM,
    ASSET_SND_CAM_OPEN,
    ASSET_SND_CAM_CLOSE,
    ASSET_SND_CAM_SWITCH,
    ASSET_SND_FOOTSTEPS,
    ASSET_SND_FOXY_RUN,
    ASSET_SND_FOXY_KNOCK,
    ASSET_SND_FREDDY_LAUGH,
    ASSET_SND_KITCHEN_POTS,
    ASSET_SND_POWER_OUT,
    ASSET_SND_FREDDY_MUSIC,     // 16 kHz IMA-ADPCM4 Flash stream (full 61.64 s)
    ASSET_SND_JUMPSCARE,
    ASSET_SND_JUMPSCARE_GF,
    ASSET_SND_6AM_CHIME,
    ASSET_SND_CHEER_6AM,
    ASSET_SND_BUTTON_LOCKED,
    ASSET_SND_NOSE_HONK,
    ASSET_SND_WINDOW_SCARE,
    ASSET_SND_FAN_LOOP,
    ASSET_SND_TITLE_MUSIC,      // 16 kHz IMA-ADPCM4 Flash stream (full 62.35 s)
    ASSET_SND_STATIC,

    // 142..146: Full uncut Phone Guy calls (8 kHz IMA-ADPCM4 streamed from Flash)
    ASSET_PHONE_NIGHT1 = 142,
    ASSET_PHONE_NIGHT2,
    ASSET_PHONE_NIGHT3,
    ASSET_PHONE_NIGHT4,
    ASSET_PHONE_NIGHT5,

    // 147..153: Newspaper, End-of-Night paychecks, and Hallucinations (160x128 RGB565_BE)
    ASSET_NEWSPAPER = 147,
    ASSET_END_NIGHT5,
    ASSET_END_NIGHT6,
    ASSET_END_NIGHT7,
    ASSET_HALLUC_FREDDY,
    ASSET_HALLUC_BONNIE0,
    ASSET_HALLUC_BONNIE1,

    // 154..166: Warning, 6 AM rolling digits, Night Intro plates, Clock & Star icons (GRAY8 alpha)
    ASSET_WARNING = 154,
    ASSET_6AM_5,
    ASSET_6AM_6,
    ASSET_6AM_AM,
    ASSET_NIGHT_INTRO_1,
    ASSET_NIGHT_INTRO_2,
    ASSET_NIGHT_INTRO_3,
    ASSET_NIGHT_INTRO_4,
    ASSET_NIGHT_INTRO_5,
    ASSET_NIGHT_INTRO_6,
    ASSET_NIGHT_INTRO_7,
    ASSET_CLOCK_ICON,
    ASSET_STAR_ICON,

    // 167..170: Custom Night portraits (32x32 RGB565_BE)
    ASSET_CN_FREDDY = 167,
    ASSET_CN_BONNIE,
    ASSET_CN_CHICA,
    ASSET_CN_FOXY,

    // 171..174: Additional original SFX (16 kHz mono signed PCM16)
    ASSET_SND_BREATH = 171,
    ASSET_SND_GARBLE,
    ASSET_SND_GF_GIGGLE,
    ASSET_SND_ROBOTVOICE,

    // 175..178: Flash-streamed 8 kHz IMA-ADPCM4 ambient & event tracks
    ASSET_STREAM_AMBIENCE = 175,
    ASSET_STREAM_EERIE,
    ASSET_STREAM_PIRATE_SONG,
    ASSET_STREAM_CIRCUS,

    ASSET_COUNT
} AssetID;

typedef struct {
    uint16_t *pixels;
    uint32_t byte_size;
    uint32_t flash_offset;
    uint16_t w;
    uint16_t h;
    uint16_t flags;
} AssetSlot;

typedef struct {
    GameScreenState screen;
    uint8_t title_cursor; // 0 = New Game, 1 = Continue
    uint8_t night;
    uint8_t hour;
    float power;
    uint8_t usage;

    bool left_door_closed;
    bool right_door_closed;
    float left_door_pos;
    float right_door_pos;
    bool left_light_on;
    bool right_light_on;
    bool left_locked;
    bool right_locked;
    float office_pan; // -1.0 (left) .. +1.0 (right)

    bool monitor_open;
    float monitor_anim; // 0.0 (down) .. 1.0 (up)
    CamID current_cam;

    RoomLoc bonnie_loc;
    RoomLoc chica_loc;
    RoomLoc freddy_loc;
    uint8_t foxy_stage; // 0..3 (3 = gone/running)
    bool foxy_running;
    uint8_t foxy_sprint_frame; // 0..5 linear sprint animation
    bool golden_freddy_office;
    bool golden_freddy_poster;

    bool easter_egg_active;
    CamID easter_egg_cam;
    bool cam_signal_lost;
    bool freddy_in_kitchen;
    bool light_flicker_off;
    bool nose_honked;
    bool phone_active;
    uint8_t volume_pct;
    bool audio_muted;
    bool show_vol_osd;

    uint8_t static_burst; // 0..255 extra noise intensity
    uint8_t powerout_phase;
    bool freddy_glow_on;
    AnimatronicID killer;

    uint8_t saved_night;
    uint8_t stars;
    bool night6_unlocked;
    bool custom_unlocked;
    uint8_t custom_ai[4];
    uint8_t custom_cursor;
    uint8_t hallucination_frame;
    bool creepy_boot;
    bool danger_ambience;

    int64_t state_elapsed_ms;
    int64_t now_ms;
    uint32_t fps_estimate;
} RenderSnapshot;

extern AssetSlot g_assets[ASSET_COUNT];
extern const CamInfo g_cam_info[CAM_COUNT];

// Load FNF1 asset pack from "assets" Flash partition into 8 MB PSRAM.
void fnaf_assets_init(void);

// Pure state-to-image resolvers:
AssetID fnaf_resolve_camera_asset(CamID cam, const RenderSnapshot *s);
AssetID fnaf_resolve_office_asset(const RenderSnapshot *s);

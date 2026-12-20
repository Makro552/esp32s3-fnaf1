#include "fnaf_assets.h"
#include <stddef.h>
#include <string.h>
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_partition.h"
#include "esp_psram.h"

static const char *TAG = "assets";

#define FNF1_MAGIC 0x31464E46u // "FNF1" LE

typedef struct __attribute__((packed)) {
    uint32_t magic;
    uint16_t version;
    uint16_t count;
} Fnf1Header;

typedef struct __attribute__((packed)) {
    uint16_t id;
    uint16_t w;
    uint16_t h;
    uint16_t flags;
    uint32_t offset;
    uint32_t byte_size;
} Fnf1Entry;

AssetSlot g_assets[ASSET_COUNT] = { 0 };

const CamInfo g_cam_info[CAM_COUNT] = {
    [CAM_1A] = { "CAM 1A", "SHOW STAGE",  12,  2 },
    [CAM_1B] = { "CAM 1B", "DINING AREA", 12,  7 },
    [CAM_1C] = { "CAM 1C", "PIRATE COVE",  4, 10 },
    [CAM_2A] = { "CAM 2A", "WEST HALL",    7, 15 },
    [CAM_2B] = { "CAM 2B", "W. CORNER",    7, 19 },
    [CAM_3]  = { "CAM 3",  "SUP. CLOSET",  2, 16 },
    [CAM_4A] = { "CAM 4A", "EAST HALL",   17, 15 },
    [CAM_4B] = { "CAM 4B", "E. CORNER",   17, 19 },
    [CAM_5]  = { "CAM 5",  "BACKSTAGE",    2,  5 },
    [CAM_6]  = { "CAM 6",  "KITCHEN",     23, 13 },
    [CAM_7]  = { "CAM 7",  "RESTROOMS",   23,  6 },
};

void fnaf_assets_init(void)
{
    memset(g_assets, 0, sizeof(g_assets));

    const esp_partition_t *part = esp_partition_find_first(
        ESP_PARTITION_TYPE_DATA, (esp_partition_subtype_t)0x40, "assets");
    if (!part) {
        ESP_LOGW(TAG, "Assets partition not found (procedural fallback active)");
        return;
    }

    Fnf1Header hdr = { 0 };
    if (esp_partition_read(part, 0, &hdr, sizeof(hdr)) != ESP_OK) {
        ESP_LOGE(TAG, "Failed reading FNF1 header");
        return;
    }

    if (hdr.magic != FNF1_MAGIC || hdr.version != 1 || hdr.count == 0 || hdr.count > ASSET_COUNT) {
        ESP_LOGW(TAG, "No valid FNF1 pack in assets partition (magic=0x%08lX) - procedural fallback active",
                 (unsigned long)hdr.magic);
        return;
    }

    uint32_t loaded = 0;
    uint32_t streamed = 0;
    size_t total_bytes = 0;

    for (uint16_t i = 0; i < hdr.count; i++) {
        Fnf1Entry ent;
        size_t ent_off = sizeof(Fnf1Header) + (size_t)i * sizeof(Fnf1Entry);
        if (esp_partition_read(part, ent_off, &ent, sizeof(ent)) != ESP_OK) {
            ESP_LOGE(TAG, "Failed reading entry %u", i);
            break;
        }
        if (ent.id >= ASSET_COUNT || ent.byte_size == 0) {
            continue;
        }
        if ((size_t)ent.offset > part->size || (size_t)ent.byte_size > part->size - (size_t)ent.offset) {
            ESP_LOGE(TAG, "Asset %u exceeds partition size", ent.id);
            break;
        }
        bool is_audio = (ent.flags & (ASSET_FLAG_PCM16 | ASSET_FLAG_ADPCM4)) != 0;
        if (!is_audio) {
            size_t bpp = (ent.flags & ASSET_FLAG_GRAY8) ? 1u : 2u;
            uint64_t need = (uint64_t)ent.w * (uint64_t)ent.h * (uint64_t)bpp;
            if (need == 0 || (uint64_t)ent.byte_size < need) {
                ESP_LOGW(TAG, "Skipping truncated visual asset %u (%ux%u, %lu B)",
                         ent.id, ent.w, ent.h, (unsigned long)ent.byte_size);
                continue;
            }
        }
        if (g_assets[ent.id].pixels != NULL) {
            heap_caps_free(g_assets[ent.id].pixels);
            g_assets[ent.id].pixels = NULL;
        }

        if (ent.flags & ASSET_FLAG_ADPCM4) {
            g_assets[ent.id].pixels = NULL;
            g_assets[ent.id].byte_size = ent.byte_size;
            g_assets[ent.id].flash_offset = ent.offset;
            g_assets[ent.id].w = ent.w;
            g_assets[ent.id].h = ent.h;
            g_assets[ent.id].flags = ent.flags;
            streamed++;
            continue;
        }

        uint16_t *buf = (uint16_t *)heap_caps_malloc(ent.byte_size, MALLOC_CAP_SPIRAM);
        if (!buf) {
            ESP_LOGE(TAG, "PSRAM alloc failed for asset %u (%lu B)", ent.id, (unsigned long)ent.byte_size);
            break;
        }

        if (esp_partition_read(part, ent.offset, buf, ent.byte_size) != ESP_OK) {
            ESP_LOGE(TAG, "Partition read failed for asset %u", ent.id);
            heap_caps_free(buf);
            break;
        }

        g_assets[ent.id].pixels = buf;
        g_assets[ent.id].byte_size = ent.byte_size;
        g_assets[ent.id].flash_offset = ent.offset;
        g_assets[ent.id].w = ent.w;
        g_assets[ent.id].h = ent.h;
        g_assets[ent.id].flags = ent.flags;
        loaded++;
        total_bytes += ent.byte_size;
    }

    ESP_LOGI(TAG, "Loaded %lu assets into PSRAM (%.2f MB used, %u KB PSRAM free) + %lu Flash ADPCM streams",
             (unsigned long)loaded,
             (double)total_bytes / (1024.0 * 1024.0),
             (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024),
             (unsigned long)streamed);
}

AssetID fnaf_resolve_camera_asset(CamID cam, const RenderSnapshot *s)
{
    bool has_f_1a = (s->freddy_loc == LOC_CAM_1A);
    bool has_b_1a = (s->bonnie_loc == LOC_CAM_1A);
    bool has_c_1a = (s->chica_loc  == LOC_CAM_1A);

    // 1. Golden Freddy poster on CAM 2B (only when Bonnie is NOT occupying CAM 2B)
    if (cam == CAM_2B && s->golden_freddy_poster && s->bonnie_loc != LOC_CAM_2B) {
        return ASSET_CAM2B_EASTER_GF;
    }

    // 2. Easter Egg override ONLY when exact animatronic occupancy matches original FNaF 1
    if (s->easter_egg_active && s->easter_egg_cam == cam) {
        switch (cam) {
            case CAM_1A:
                if (has_f_1a && has_b_1a && has_c_1a) return ASSET_CAM1A_EASTER_STARE;
                if (has_f_1a && !has_b_1a && !has_c_1a) return ASSET_CAM1A_F_STARE;
                break;
            case CAM_1C:
                if (s->foxy_stage >= 3) return ASSET_CAM1C_EASTER_ITS_ME;
                break;
            case CAM_4A:
                if (s->chica_loc != LOC_CAM_4A && s->freddy_loc != LOC_CAM_4A) {
                    return ASSET_CAM4A_EASTER_CRY;
                }
                break;
            case CAM_5:
                if (s->bonnie_loc != LOC_CAM_5) return ASSET_CAM5_EASTER_STARE;
                break;
            default: break;
        }
    }

    // 3. Special cameras
    if (cam == CAM_1A) {
        if (!has_f_1a && !has_b_1a && !has_c_1a) return ASSET_CAM1A_NONE;
        if (has_b_1a && has_c_1a) return ASSET_CAM1A_FBC;
        if (has_b_1a) return ASSET_CAM1A_FB;
        if (has_c_1a) return ASSET_CAM1A_FC;
        return ASSET_CAM1A_F;
    }

    if (cam == CAM_1C) {
        uint8_t st = s->foxy_stage > 3 ? 3 : s->foxy_stage;
        return (AssetID)(ASSET_CAM1C_STAGE0 + st);
    }

    if (cam == CAM_6) {
        return ASSET_CAM6_AUDIO_ONLY;
    }

    // 4. Authentic FNaF 1 camera priority: Chica > Bonnie > Freddy (Foxy sprint overrides Bonnie on 2A)
    RoomLoc loc = (RoomLoc)cam;
    switch (cam) {
        case CAM_1B:
            if (s->chica_loc  == loc) return ASSET_CAM1B_CHICA;
            if (s->bonnie_loc == loc) return ASSET_CAM1B_BONNIE;
            if (s->freddy_loc == loc) return ASSET_CAM1B_FREDDY;
            return ASSET_CAM1B_EMPTY;

        case CAM_2A:
            if (s->foxy_running) {
                uint8_t fidx = (s->foxy_sprint_frame < 6) ? s->foxy_sprint_frame : 5;
                return (AssetID)(ASSET_CAM2A_FOXY_0 + fidx);
            }
            if (s->bonnie_loc == loc) return ASSET_CAM2A_BONNIE;
            return ASSET_CAM2A_EMPTY;

        case CAM_2B:
            if (s->bonnie_loc == loc) return ASSET_CAM2B_BONNIE;
            return ASSET_CAM2B_EMPTY;

        case CAM_3:
            if (s->bonnie_loc == loc) return ASSET_CAM3_BONNIE;
            return ASSET_CAM3_EMPTY;

        case CAM_4A:
            if (s->chica_loc  == loc) return ASSET_CAM4A_CHICA;
            if (s->freddy_loc == loc) return ASSET_CAM4A_FREDDY;
            return ASSET_CAM4A_EMPTY;

        case CAM_4B:
            if (s->chica_loc  == loc) return ASSET_CAM4B_CHICA;
            if (s->freddy_loc == loc) return ASSET_CAM4B_FREDDY;
            return ASSET_CAM4B_EMPTY;

        case CAM_5:
            if (s->bonnie_loc == loc) return ASSET_CAM5_BONNIE;
            return ASSET_CAM5_EMPTY;

        case CAM_7:
            if (s->chica_loc  == loc) return ASSET_CAM7_CHICA;
            if (s->freddy_loc == loc) return ASSET_CAM7_FREDDY;
            return ASSET_CAM7_EMPTY;

        default:
            return ASSET_CAM1B_EMPTY;
    }
}

AssetID fnaf_resolve_office_asset(const RenderSnapshot *s)
{
    if (s->screen == STATE_POWER_OUT) {
        return (s->powerout_phase == 1 && s->freddy_glow_on)
            ? ASSET_OFFICE_POWER_OUT_FREDDY
            : ASSET_OFFICE_POWER_OUT;
    }
    if (s->golden_freddy_office) {
        return ASSET_OFFICE_GOLDEN_FREDDY;
    }
    if (!s->light_flicker_off) {
        if (s->left_light_on) {
            return (s->bonnie_loc == LOC_LEFT_DOOR) ? ASSET_OFFICE_LEFT_BONNIE : ASSET_OFFICE_LEFT_EMPTY;
        }
        if (s->right_light_on) {
            return (s->chica_loc == LOC_RIGHT_DOOR) ? ASSET_OFFICE_RIGHT_CHICA : ASSET_OFFICE_RIGHT_EMPTY;
        }
    }
    return ASSET_OFFICE_DARK;
}

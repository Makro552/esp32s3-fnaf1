#include "renderer.h"
#include "hw_config.h"
#include "input.h"
#include "lcd.h"
#include "font5x7.h"
#include <stdio.h>
#include <string.h>

static inline void fb_pset(uint16_t *fb, int x, int y, uint16_t col)
{
    if ((unsigned)x < LCD_W && (unsigned)y < LCD_H) {
        fb[y * LCD_W + x] = col;
    }
}

static void fb_fill(uint16_t *fb, uint16_t col)
{
    for (int i = 0; i < LCD_W * LCD_H; i++) {
        fb[i] = col;
    }
}

static void fb_rect(uint16_t *fb, int x, int y, int w, int h, uint16_t col)
{
    if (w <= 0 || h <= 0) return;
    int x0 = x < 0 ? 0 : x;
    int y0 = y < 0 ? 0 : y;
    int x1 = (x + w > LCD_W) ? LCD_W : (x + w);
    int y1 = (y + h > LCD_H) ? LCD_H : (y + h);
    for (int py = y0; py < y1; py++) {
        uint16_t *row = &fb[py * LCD_W];
        for (int px = x0; px < x1; px++) {
            row[px] = col;
        }
    }
}

static void fb_box(uint16_t *fb, int x, int y, int w, int h, uint16_t col)
{
    fb_rect(fb, x, y, w, 1, col);
    fb_rect(fb, x, y + h - 1, w, 1, col);
    fb_rect(fb, x, y, 1, h, col);
    fb_rect(fb, x + w - 1, y, 1, h, col);
}

static void fb_circle(uint16_t *fb, int cx, int cy, int r, uint16_t col)
{
    int r2 = r * r;
    for (int dy = -r; dy <= r; dy++) {
        for (int dx = -r; dx <= r; dx++) {
            if (dx * dx + dy * dy <= r2) {
                fb_pset(fb, cx + dx, cy + dy, col);
            }
        }
    }
}

static void fb_char(uint16_t *fb, int x, int y, char c, uint16_t fg, int scale)
{
    const uint8_t *g = &font5x7[(uint8_t)c * 5];
    for (int col = 0; col < 5; col++) {
        uint8_t bits = g[col];
        for (int row = 0; row < 8; row++) {
            if ((bits >> row) & 1) {
                if (scale == 1) {
                    fb_pset(fb, x + col, y + row, fg);
                } else {
                    fb_rect(fb, x + col * scale, y + row * scale, scale, scale, fg);
                }
            }
        }
    }
}

static void fb_text(uint16_t *fb, int x, int y, const char *s, uint16_t fg, int scale)
{
    int adv = 6 * scale;
    for (; *s; s++, x += adv) {
        if (x >= LCD_W) break;
        if (x + adv > 0) {
            fb_char(fb, x, y, *s, fg, scale);
        }
    }
}

static void fb_text_shadow(uint16_t *fb, int x, int y, const char *s, uint16_t fg, int scale)
{
    fb_text(fb, x + 1, y + 1, s, COL_BLACK, scale);
    fb_text(fb, x, y, s, fg, scale);
}

// Blit PSRAM asset (160x128, 200x128, or 240x128) with horizontal pan offset `src_x`.
static bool fb_blit_pan(uint16_t *fb, AssetID id, int src_x)
{
    if (id >= ASSET_COUNT || g_assets[id].pixels == NULL) return false;
    const AssetSlot *a = &g_assets[id];
    if (a->w < LCD_W || a->h < LCD_H) return false;

    if (src_x < 0) src_x = 0;
    int max_x = (int)a->w - LCD_W;
    if (src_x > max_x) src_x = max_x;

    if (a->w == LCD_W && src_x == 0) {
        memcpy(fb, a->pixels, LCD_W * LCD_H * 2);
        return true;
    }

    for (int y = 0; y < LCD_H; y++) {
        memcpy(&fb[y * LCD_W], &a->pixels[y * a->w + src_x], LCD_W * 2);
    }
    return true;
}

static uint8_t calc_fade_255(int64_t elapsed_ms, int64_t fade_in_ms, int64_t hold_end_ms, int64_t total_ms)
{
    if (elapsed_ms < 0) return 0;
    if (fade_in_ms > 0 && elapsed_ms < fade_in_ms) {
        return (uint8_t)((elapsed_ms * 255) / fade_in_ms);
    }
    if (elapsed_ms >= hold_end_ms) {
        int64_t fade_out_len = total_ms - hold_end_ms;
        if (fade_out_len <= 0 || elapsed_ms >= total_ms) return 0;
        return (uint8_t)(((total_ms - elapsed_ms) * 255) / fade_out_len);
    }
    return 255;
}

// Blit PSRAM RGB565_BE asset scaled by brightness alpha255 (0=black, 255=full).
static bool fb_blit_pan_fade(uint16_t *fb, AssetID id, int src_x, uint8_t alpha255)
{
    if (alpha255 == 0) {
        fb_fill(fb, COL_BLACK);
        return true;
    }
    if (alpha255 >= 250) {
        return fb_blit_pan(fb, id, src_x);
    }
    if (id >= ASSET_COUNT || g_assets[id].pixels == NULL) return false;
    const AssetSlot *a = &g_assets[id];
    if (a->w < LCD_W || a->h < LCD_H) return false;

    if (src_x < 0) src_x = 0;
    int max_x = (int)a->w - LCD_W;
    if (src_x > max_x) src_x = max_x;

    for (int y = 0; y < LCD_H; y++) {
        const uint16_t *src_row = &a->pixels[y * a->w + src_x];
        uint16_t *dst_row = &fb[y * LCD_W];
        for (int x = 0; x < LCD_W; x++) {
            uint16_t px = __builtin_bswap16(src_row[x]);
            uint32_t r = (((px >> 11) & 0x1Fu) * alpha255) >> 8;
            uint32_t g = (((px >> 5)  & 0x3Fu) * alpha255) >> 8;
            uint32_t b = ((px & 0x1Fu)         * alpha255) >> 8;
            dst_row[x] = __builtin_bswap16((uint16_t)((r << 11) | (g << 5) | b));
        }
    }
    return true;
}

// Alpha-blend a GRAY8 white mask sprite at (dst_x, dst_y), clipped vertically to [clip_y0, clip_y1).
static void fb_blit_gray8_clipped(uint16_t *fb, AssetID id, int dst_x, int dst_y,
                                  int clip_y0, int clip_y1, uint8_t bright255)
{
    if (bright255 == 0 || id >= ASSET_COUNT || g_assets[id].pixels == NULL) return;
    const AssetSlot *a = &g_assets[id];
    if (!(a->flags & ASSET_FLAG_GRAY8)) return;

    if (clip_y0 < 0) clip_y0 = 0;
    if (clip_y1 > LCD_H) clip_y1 = LCD_H;
    if (clip_y0 >= clip_y1) return;

    const uint8_t *src = (const uint8_t *)a->pixels;
    for (int sy = 0; sy < (int)a->h; sy++) {
        int dy = dst_y + sy;
        if (dy < clip_y0 || dy >= clip_y1) continue;
        const uint8_t *srow = &src[sy * a->w];
        uint16_t *drow = &fb[dy * LCD_W];
        for (int sx = 0; sx < (int)a->w; sx++) {
            int dx = dst_x + sx;
            if ((unsigned)dx >= LCD_W) continue;
            uint32_t av = ((uint32_t)srow[sx] * bright255) >> 8;
            if (av == 0) continue;
            if (av >= 248) {
                drow[dx] = COL_WHITE;
            } else {
                uint32_t inv = 255u - av;
                uint16_t bg = __builtin_bswap16(drow[dx]);
                uint32_t r = (((bg >> 11) & 0x1Fu) * inv + 31u * av) >> 8;
                uint32_t g = (((bg >> 5)  & 0x3Fu) * inv + 63u * av) >> 8;
                uint32_t b = ((bg & 0x1Fu)         * inv + 31u * av) >> 8;
                drow[dx] = __builtin_bswap16((uint16_t)((r << 11) | (g << 5) | b));
            }
        }
    }
}

static void draw_6am_confetti(uint16_t *fb, int64_t t_ms, uint8_t fade255)
{
    if (t_ms < 0 || fade255 == 0) return;

    static const uint8_t k_rgb[7][3] = {
        { 255,  70, 180 }, // Pink
        { 255, 225,  45 }, // Gold
        {  65, 225, 255 }, // Cyan
        {  75, 245, 110 }, // Green
        { 255,  65,  65 }, // Red
        { 190,  95, 255 }, // Purple
        { 245, 245, 255 }, // White
    };

    uint16_t palette[7];
    for (int c = 0; c < 7; c++) {
        uint8_t r = (uint8_t)(((uint32_t)k_rgb[c][0] * fade255) >> 8);
        uint8_t g = (uint8_t)(((uint32_t)k_rgb[c][1] * fade255) >> 8);
        uint8_t b = (uint8_t)(((uint32_t)k_rgb[c][2] * fade255) >> 8);
        palette[c] = RGB565_BE(r, g, b);
    }

    for (int i = 0; i < 48; i++) {
        uint32_t h = (uint32_t)(i + 1) * 2654435761u;
        int x, y;
        if (i < 24) {
            int vx = (int)((h >> 8) % 85) - 42;
            int vy0 = -(int)((h >> 16) % 78 + 24);
            int flutter = (int)(((t_ms / 90 + i) & 3)) - 1;
            x = 80 + ((int)((h >> 4) % 41) - 20) + (int)((vx * t_ms) / 1000) + flutter;
            y = 56 + (int)((vy0 * t_ms) / 1000 + (115LL * t_ms * t_ms) / 2000000LL);
        } else {
            int speed_y = 32 + (int)((h >> 12) % 36);
            y = (int)(((t_ms * speed_y) / 1000 + (h >> 4) % 140) % 140) - 8;
            int phase = (int)((t_ms / 80 + (h & 31)) & 15);
            int sway = (phase < 8 ? phase : 16 - phase) - 4;
            x = (int)((h >> 20) % 156) + sway;
        }

        int shape = (int)((t_ms / 75 + i) % 3);
        int pw = (shape == 0) ? 3 : ((shape == 1) ? 2 : 3);
        int ph = (shape == 0) ? 2 : ((shape == 1) ? 3 : 3);
        fb_rect(fb, x, y, pw, ph, palette[h % 7]);
    }
}

// Blit colorkeyed sprite (doors) at (dst_x, dst_y) over framebuffer.
static bool fb_blit_colorkey(uint16_t *fb, AssetID id, int dst_x, int dst_y)
{
    if (id >= ASSET_COUNT || g_assets[id].pixels == NULL) return false;
    const AssetSlot *a = &g_assets[id];

    for (int sy = 0; sy < (int)a->h; sy++) {
        int dy = dst_y + sy;
        if ((unsigned)dy >= LCD_H) continue;
        const uint16_t *src_row = &a->pixels[sy * a->w];
        uint16_t *dst_row = &fb[dy * LCD_W];
        for (int sx = 0; sx < (int)a->w; sx++) {
            int dx = dst_x + sx;
            if ((unsigned)dx >= LCD_W) continue;
            uint16_t px = src_row[sx];
            if (px != ASSET_COLORKEY_BE) {
                dst_row[dx] = px;
            }
        }
    }
    return true;
}

// Blit opaque rectangular sprite patch (such as the desk fan) with clipping.
static bool fb_blit_rect(uint16_t *fb, AssetID id, int dst_x, int dst_y)
{
    if (id >= ASSET_COUNT || g_assets[id].pixels == NULL) return false;
    const AssetSlot *a = &g_assets[id];
    int sx_start = (dst_x < 0) ? -dst_x : 0;
    int dx_start = (dst_x < 0) ? 0 : dst_x;
    int copy_w = (int)a->w - sx_start;
    if (dx_start + copy_w > LCD_W) copy_w = LCD_W - dx_start;
    if (copy_w <= 0) return true;

    for (int sy = 0; sy < (int)a->h; sy++) {
        int dy = dst_y + sy;
        if ((unsigned)dy < LCD_H) {
            memcpy(&fb[dy * LCD_W + dx_start], &a->pixels[sy * a->w + sx_start], (size_t)copy_w * 2);
        }
    }
    return true;
}

// Blend authentic original FNaF 1 TV static frames (ASSET_STATIC_0..7) at alpha16 (0..16).
static void apply_original_static(uint16_t *fb, int64_t now_ms, uint8_t alpha16)
{
    if (alpha16 == 0) return;
    if (alpha16 > 16) alpha16 = 16;

    AssetID sid = (AssetID)(ASSET_STATIC_0 + ((now_ms / 40) % 8));
    if (g_assets[sid].pixels == NULL || !(g_assets[sid].flags & ASSET_FLAG_GRAY8)) {
        return;
    }

    const uint8_t *st = (const uint8_t *)g_assets[sid].pixels;
    const int n = LCD_W * LCD_H;

    if (alpha16 == 16) {
        for (int i = 0; i < n; i++) {
            uint8_t g = st[i];
            uint16_t v = (uint16_t)(((g & 0xF8) << 8) | ((g & 0xFC) << 3) | (g >> 3));
            fb[i] = __builtin_bswap16(v);
        }
        return;
    }

    const uint32_t inv = 16u - alpha16;
    for (int i = 0; i < n; i++) {
        uint16_t px = __builtin_bswap16(fb[i]);
        uint8_t g = st[i];
        uint32_t r  = (((px >> 11) & 0x1Fu) * inv + (uint32_t)(g >> 3) * alpha16) >> 4;
        uint32_t gr = (((px >> 5)  & 0x3Fu) * inv + (uint32_t)(g >> 2) * alpha16) >> 4;
        uint32_t b  = ((px & 0x1Fu)         * inv + (uint32_t)(g >> 3) * alpha16) >> 4;
        fb[i] = __builtin_bswap16((uint16_t)((r << 11) | (gr << 5) | b));
    }
}

static void draw_animatronic_silhouette(uint16_t *fb, AnimatronicID who, int cx, int cy, int scale, bool eyes_glow)
{
    uint16_t body_col = COL_BLACK;
    uint16_t accent_col = COL_DARK_GRAY;
    uint16_t eye_col = eyes_glow ? COL_WHITE : RGB565_BE(170, 170, 180);

    switch (who) {
        case ANIM_BONNIE: body_col = RGB565_BE(48, 36, 92); accent_col = RGB565_BE(74, 58, 130); break;
        case ANIM_CHICA:  body_col = RGB565_BE(125, 102, 24); accent_col = RGB565_BE(185, 175, 145); break;
        case ANIM_FREDDY: body_col = RGB565_BE(88, 52, 26); accent_col = RGB565_BE(28, 22, 18); break;
        case ANIM_FOXY:   body_col = RGB565_BE(118, 36, 30); accent_col = RGB565_BE(65, 24, 22); break;
        default:          body_col = RGB565_BE(168, 138, 28); break;
    }
    fb_rect(fb, cx - 10 * scale, cy + 7 * scale, 20 * scale, 22 * scale, body_col);
    fb_circle(fb, cx, cy, 9 * scale, body_col);
    fb_rect(fb, cx - 4 * scale, cy - 2 * scale, 2 * scale, 2 * scale, eye_col);
    fb_rect(fb, cx + 3 * scale, cy - 2 * scale, 2 * scale, 2 * scale, eye_col);
    (void)accent_col;
}

static void draw_hud(uint16_t *fb, const RenderSnapshot *s, uint32_t fps)
{
    char buf[32];

    int disp_hour = (s->hour == 0) ? 12 : s->hour;
    snprintf(buf, sizeof(buf), "%d AM", disp_hour);
    fb_text_shadow(fb, LCD_W - 34, 4, buf, COL_WHITE, 1);

    snprintf(buf, sizeof(buf), "NIGHT %d", s->night);
    fb_text_shadow(fb, LCD_W - 46, 14, buf, COL_SILVER, 1);

    int pwr = (int)s->power;
    if (pwr < 0) pwr = 0;
    snprintf(buf, sizeof(buf), "PWR:%d%%", pwr);
    fb_text_shadow(fb, 4, LCD_H - 19, buf, (pwr <= 15) ? COL_RED : COL_WHITE, 1);

    fb_text_shadow(fb, 4, LCD_H - 10, "USG:", COL_SILVER, 1);
    for (int i = 0; i < 5; i++) {
        uint16_t bar_col = COL_DARK_GRAY;
        if (i < s->usage) {
            if (i < 2) bar_col = COL_GREEN;
            else if (i < 4) bar_col = COL_YELLOW;
            else bar_col = COL_RED;
        }
        fb_rect(fb, 29 + i * 7, LCD_H - 10, 5, 7, bar_col);
    }

#ifdef FNAF_SHOW_FPS
    snprintf(buf, sizeof(buf), "%luF", (unsigned long)fps);
    fb_text_shadow(fb, LCD_W - 22, LCD_H - 10, buf, COL_GRAY, 1);
#else
    (void)fps;
#endif
}

static void draw_procedural_camera(uint16_t *fb, const RenderSnapshot *s)
{
    CamID cam = s->current_cam;

    if (cam == CAM_6) {
        fb_fill(fb, COL_BLACK);
        fb_text(fb, 26, 48, "CAMERA DISABLED", COL_SILVER, 1);
        fb_text(fb, 44, 62, "- AUDIO ONLY -", COL_AMBER, 1);
        return;
    }

    fb_fill(fb, RGB565_BE(14, 16, 22));
    fb_rect(fb, 12, 20, 136, 80, RGB565_BE(20, 22, 28));
    RoomLoc loc = (RoomLoc)cam;
    if (s->freddy_loc == loc)      draw_animatronic_silhouette(fb, ANIM_FREDDY, 80, 54, 1, true);
    else if (s->chica_loc == loc)  draw_animatronic_silhouette(fb, ANIM_CHICA,  80, 54, 1, true);
    else if (s->bonnie_loc == loc) draw_animatronic_silhouette(fb, ANIM_BONNIE, 80, 54, 1, true);
}

static void draw_camera_overlay(uint16_t *fb, const RenderSnapshot *s)
{
    uint8_t alpha = s->cam_signal_lost
        ? 13
        : (uint8_t)(4 + ((int)s->static_burst * 9) / 255);
    apply_original_static(fb, s->now_ms, alpha);

    fb_box(fb, 2, 2, LCD_W - 4, LCD_H - 4, COL_GRAY);

    if ((s->now_ms / 450) % 2 == 0) {
        fb_circle(fb, 11, 10, 3, COL_RED);
    }
    fb_text_shadow(fb, 18, 7, "REC", COL_WHITE, 1);

    char cam_hdr[32];
    snprintf(cam_hdr, sizeof(cam_hdr), "< %s >", g_cam_info[s->current_cam].code);
    fb_text_shadow(fb, 44, 7, cam_hdr, COL_GREEN, 1);

    // Room name sits bottom-right above minimap (like original FNaF 1), leaving top-center clear for Freddy's eyes
    const char *rname = g_cam_info[s->current_cam].name;
    int rx = LCD_W - 5 - (int)strlen(rname) * 6;
    if (rx < 4) rx = 4;
    fb_text_shadow(fb, rx, LCD_H - 45, rname, COL_SILVER, 1);

    int mx = LCD_W - 34;
    int my = LCD_H - 36;
    fb_rect(fb, mx, my, 29, 24, RGB565_BE(10, 14, 18));
    fb_box(fb, mx, my, 29, 24, COL_GRAY);
    for (int i = 0; i < CAM_COUNT; i++) {
        int px = mx + g_cam_info[i].map_x;
        int py = my + g_cam_info[i].map_y;
        uint16_t dot = (i == (int)s->current_cam) ? COL_GREEN : COL_GRAY;
        fb_rect(fb, px, py, 2, 2, dot);
    }
}

static void draw_procedural_office(uint16_t *fb, const RenderSnapshot *s)
{
    (void)s;
    fb_fill(fb, RGB565_BE(20, 20, 26));
    fb_rect(fb, 40, 80, 80, 26, RGB565_BE(42, 34, 28));
}

static int calc_camera_pan_x(int64_t now_ms, int max_pan)
{
    if (max_pan <= 0) return 0;
    // Authentic FNaF 1 camera pan: 2 s hold left, 5 s pan right, 2 s hold right, 5 s pan left
    int phase = (int)(now_ms % 14000);
    if (phase < 2000) return 0;
    if (phase < 7000) return ((phase - 2000) * max_pan) / 5000;
    if (phase < 9000) return max_pan;
    return ((14000 - phase) * max_pan) / 5000;
}

void renderer_draw_frame(uint16_t *fb, const RenderSnapshot *s, uint32_t fps)
{
    switch (s->screen) {
        case STATE_WARNING: {
            if (s->creepy_boot) {
                AssetID bid = (s->state_elapsed_ms < 900) ? ASSET_HALLUC_BONNIE0 : ASSET_HALLUC_BONNIE1;
                if (!fb_blit_pan(fb, bid, 0)) fb_fill(fb, COL_BLACK);
            } else {
                fb_fill(fb, COL_BLACK);
                uint8_t fade = calc_fade_255(s->state_elapsed_ms, 500, 2700, 3300);
                if (g_assets[ASSET_WARNING].pixels != NULL) {
                    fb_blit_gray8_clipped(fb, ASSET_WARNING, 8, 45, 0, LCD_H, fade);
                } else {
                    fb_text(fb, 59, 48, "WARNING!", COL_WHITE, 1);
                    fb_text(fb, 20, 62, "CONTAINS LOUD NOISES", COL_SILVER, 1);
                    fb_text(fb, 26, 72, "AND FLASHING LIGHTS", COL_SILVER, 1);
                }
            }
            break;
        }

        case STATE_TITLE: {
            // Authentic steady Freddy with rare 90 ms twitches every ~2.3-4.1 s
            AssetID tid = ASSET_TITLE_0;
            uint32_t slot = (uint32_t)(s->now_ms / 90);
            uint32_t h = (slot * 2654435761u) >> 24;
            if (h == 7) tid = ASSET_TITLE_3;
            else if (h == 19 || h == 42) tid = ASSET_TITLE_2;
            else if (h == 88 || h == 131 || h == 210) tid = ASSET_TITLE_1;

            if (!fb_blit_pan(fb, tid, 0)) {
                fb_fill(fb, COL_BLACK);
                fb_text(fb, 10, 10, "FIVE NIGHTS", COL_WHITE, 1);
                fb_text(fb, 10, 20, "AT FREDDY'S", COL_WHITE, 1);
                fb_text(fb, 10, 38, "NO assets.bin", COL_YELLOW, 1);
                fb_text(fb, 10, 48, "FLASH @ 0x210000", COL_SILVER, 1);
                fb_text(fb, 20, 75, "New Game", COL_WHITE, 1);
                fb_text(fb, 20, 91, "Continue", COL_WHITE, 1);
            }

            // Earned completion stars under logo
            for (int i = 0; i < s->stars && i < 3; i++) {
                fb_blit_gray8_clipped(fb, ASSET_STAR_ICON, 10 + i * 13, 63, 0, LCD_H, 255);
            }

            // Selection arrows ">>" matching original menu positions + unlockable modes
            static const int cur_ys[4] = { 75, 91, 111, 119 };
            uint8_t cidx = (s->title_cursor < 4) ? s->title_cursor : 0;
            fb_text(fb, 6, cur_ys[cidx], ">>", COL_WHITE, 1);

            char nbuf[16];
            snprintf(nbuf, sizeof(nbuf), "Night %d", s->night);
            fb_text(fb, 20, 102, nbuf, COL_SILVER, 1);

            if (s->night6_unlocked) {
                fb_text(fb, 20, 111, "6th Night", COL_WHITE, 1);
            }
            if (s->custom_unlocked) {
                fb_text(fb, 20, 119, "Custom Night", COL_WHITE, 1);
            }

            // Subtle original FNaF 1 TV static + drifting menu bar + brief horizontal glitch lines
            apply_original_static(fb, s->now_ms, 3);
            int scan_y = (int)((s->now_ms / 32) % LCD_H);
            fb_rect(fb, 0, scan_y, LCD_W, 1, RGB565_BE(75, 75, 80));
            uint32_t gslot = (uint32_t)(s->now_ms / 75);
            uint32_t gh = (gslot * 2654435761u) >> 24;
            if (gh < 22) {
                int gy = (int)((gh * 53u) % LCD_H);
                fb_rect(fb, 0, gy, LCD_W, (gh & 1) ? 2 : 1, RGB565_BE(190, 190, 200));
            }
            break;
        }

        case STATE_NEWSPAPER: {
            uint8_t fade = calc_fade_255(s->state_elapsed_ms, 800, 6500, 7500);
            if (!fb_blit_pan_fade(fb, ASSET_NEWSPAPER, 0, fade)) {
                fb_fill(fb, COL_BLACK);
                fb_text(fb, 47, 52, "HELP WANTED", COL_WHITE, 1);
                fb_text(fb, 17, 66, "FREDDY FAZBEAR'S PIZZA", COL_SILVER, 1);
            }
            break;
        }

        case STATE_NIGHT_INTRO: {
            fb_fill(fb, COL_BLACK);
            uint8_t fade = calc_fade_255(s->state_elapsed_ms, 300, 2400, 2800);
            int idx = (s->night >= 1 && s->night <= 7) ? (s->night - 1) : 0;
            AssetID nid = (AssetID)(ASSET_NIGHT_INTRO_1 + idx);
            if (g_assets[nid].pixels != NULL) {
                fb_blit_gray8_clipped(fb, nid, 38, 44, 0, LCD_H, fade);
            } else {
                char ibuf[16];
                fb_text(fb, 56, 52, "12:00 AM", COL_WHITE, 1);
                snprintf(ibuf, sizeof(ibuf), "NIGHT %d", s->night);
                fb_text(fb, 59, 64, ibuf, COL_SILVER, 1);
            }

            if (s->state_elapsed_ms < 260) {
                apply_original_static(fb, s->now_ms, 10);
                int y1 = (int)((s->now_ms * 7) % LCD_H);
                fb_rect(fb, 0, y1, LCD_W, 2, COL_WHITE);
                fb_rect(fb, 0, (y1 + 43) % LCD_H, LCD_W, 1, COL_SILVER);
            }
            if (s->state_elapsed_ms >= 1800) {
                fb_blit_gray8_clipped(fb, ASSET_CLOCK_ICON, 140, 108, 0, LCD_H, fade);
            }
            break;
        }

        case STATE_CUSTOM_NIGHT: {
            fb_fill(fb, COL_BLACK);
            fb_text(fb, 35, 6, "CUSTOMIZE NIGHT", COL_WHITE, 1);

            static const char *labels[4] = { "FRD", "BON", "CHI", "FOX" };
            char abuf[12];
            for (int i = 0; i < 4; i++) {
                int px = 6 + i * 38;
                int py = 24;
                fb_blit_rect(fb, (AssetID)(ASSET_CN_FREDDY + i), px, py);
                bool sel = (s->custom_cursor == i);
                fb_box(fb, px - 1, py - 1, 34, 34, sel ? COL_YELLOW : COL_GRAY);
                fb_text(fb, px + 7, 60, labels[i], sel ? COL_YELLOW : COL_SILVER, 1);
                snprintf(abuf, sizeof(abuf), "<%2u>", (unsigned)s->custom_ai[i]);
                fb_text(fb, px + 4, 72, abuf, sel ? COL_YELLOW : COL_WHITE, 1);
            }

            bool ready_sel = (s->custom_cursor == 4);
            uint16_t rcol = ready_sel ? COL_YELLOW : COL_SILVER;
            fb_box(fb, 52, 98, 56, 16, rcol);
            fb_text(fb, 65, 102, "READY", rcol, 1);
            if (input_has_cardkb()) {
                fb_text(fb, 17, 118, "A/D:SEL Q/E:AI K:BACK", COL_SILVER, 1);
            } else {
                fb_text(fb, 14, 118, "DOOR:SEL L:AI L+R:BACK", COL_SILVER, 1);
            }
            break;
        }

        case STATE_PLAYING: {
            if (s->monitor_anim > 0.05f && s->monitor_anim < 0.95f) {
                int f = (int)(s->monitor_anim * 5.0f);
                if (f < 0) f = 0;
                if (f > 4) f = 4;
                if (!fb_blit_pan(fb, (AssetID)(ASSET_MON_FLIP_0 + f), 0)) {
                    fb_fill(fb, COL_BLACK);
                    int shutter_y = (int)((1.0f - s->monitor_anim) * LCD_H);
                    fb_rect(fb, 0, shutter_y, LCD_W, 8, COL_SILVER);
                }
                draw_hud(fb, s, fps);
                break;
            }

            if (s->monitor_open) {
                if (s->cam_signal_lost) {
                    fb_fill(fb, COL_BLACK);
                } else {
                    AssetID id = fnaf_resolve_camera_asset(s->current_cam, s);
                    if (id == ASSET_CAM6_AUDIO_ONLY) {
                        draw_procedural_camera(fb, s);
                    } else {
                        int pan_x = calc_camera_pan_x(s->now_ms, 200 - LCD_W);
                        if (!fb_blit_pan(fb, id, pan_x)) {
                            draw_procedural_camera(fb, s);
                        }
                    }
                }
                draw_camera_overlay(fb, s);
            } else {
                AssetID oid = fnaf_resolve_office_asset(s);
                int src_x = (int)((s->office_pan + 1.0f) * 0.5f * (float)(240 - LCD_W) + 0.5f);
                if (src_x < 0) src_x = 0;
                if (src_x > (240 - LCD_W)) src_x = (240 - LCD_W);

                if (!fb_blit_pan(fb, oid, src_x)) {
                    draw_procedural_office(fb, s);
                }

                // Original 3-frame spinning desk fan (hidden behind Golden Freddy, stops on Power Out)
                if (!s->golden_freddy_office) {
                    int fan_f = (int)((s->now_ms / 40) % 3);
                    fb_blit_rect(fb, (AssetID)(ASSET_FAN_0 + fan_f), 117 - src_x, 54);
                }

                if (s->nose_honked) {
                    fb_text_shadow(fb, 90 - src_x, 34, "HONK!", COL_YELLOW, 1);
                }

                int lf = (int)(s->left_door_pos * 5.0f + 0.5f);
                if (lf < 0) lf = 0;
                if (lf > 5) lf = 5;
                if (lf > 0) {
                    fb_blit_colorkey(fb, (AssetID)(ASSET_LDOOR_0 + lf), 11 - src_x, 0);
                }

                int rf = (int)(s->right_door_pos * 5.0f + 0.5f);
                if (rf < 0) rf = 0;
                if (rf > 5) rf = 5;
                if (rf > 0) {
                    fb_blit_colorkey(fb, (AssetID)(ASSET_RDOOR_0 + rf), 191 - src_x, 0);
                }

                int l_btn_x = 46 - src_x;
                int r_btn_x = 186 - src_x;
                if (l_btn_x >= 0 && l_btn_x + 4 < LCD_W) {
                    fb_rect(fb, l_btn_x, 56, 4, 5, s->left_locked ? COL_GRAY : (s->left_door_closed ? COL_GREEN : COL_RED));
                    fb_rect(fb, l_btn_x, 63, 4, 5, s->left_locked ? COL_GRAY : (s->left_light_on ? COL_WHITE : COL_AMBER));
                }
                if (r_btn_x >= 0 && r_btn_x + 4 < LCD_W) {
                    fb_rect(fb, r_btn_x, 56, 4, 5, s->right_locked ? COL_GRAY : (s->right_door_closed ? COL_GREEN : COL_RED));
                    fb_rect(fb, r_btn_x, 63, 4, 5, s->right_locked ? COL_GRAY : (s->right_light_on ? COL_WHITE : COL_AMBER));
                }

                if (s->golden_freddy_office && ((s->now_ms / 120) % 3 == 0)) {
                    fb_text_shadow(fb, 46, 36, "IT'S ME", COL_WHITE, 2);
                }

                if (s->phone_active) {
                    fb_rect(fb, 4, 4, 54, 11, COL_BLACK);
                    fb_box(fb, 4, 4, 54, 11, COL_GRAY);
                    fb_text(fb, 7, 6, input_has_cardkb() ? "MUTE [K]" : "MUTE L+R", COL_WHITE, 1);
                }
            }

            draw_hud(fb, s, fps);

            if (s->hallucination_frame > 0) {
                if (s->hallucination_frame == 1) {
                    fb_blit_pan(fb, ASSET_HALLUC_FREDDY, 0);
                } else if (s->hallucination_frame == 2) {
                    fb_blit_pan(fb, ASSET_HALLUC_BONNIE0, 0);
                } else if (s->hallucination_frame == 3) {
                    fb_blit_pan(fb, ASSET_HALLUC_BONNIE1, 0);
                } else if (s->hallucination_frame == 4) {
                    fb_fill(fb, COL_BLACK);
                    fb_text(fb, 38, 56, "IT'S ME", COL_WHITE, 2);
                }
            }
            break;
        }

        case STATE_POWER_OUT: {
            if (s->powerout_phase >= 2) {
                fb_fill(fb, COL_BLACK);
            } else {
                AssetID pid = (s->powerout_phase == 1 && s->freddy_glow_on)
                    ? ASSET_OFFICE_POWER_OUT_FREDDY
                    : ASSET_OFFICE_POWER_OUT;
                if (!fb_blit_pan(fb, pid, 0)) {
                    fb_fill(fb, COL_BLACK);
                    if (s->powerout_phase == 1 && s->freddy_glow_on) {
                        draw_animatronic_silhouette(fb, ANIM_FREDDY, 28, 60, 2, true);
                    }
                }
            }
            break;
        }

        case STATE_JUMPSCARE: {
            int raw_f = (int)(s->state_elapsed_ms / 55);
            int f = raw_f % 7;
            if (s->killer == ANIM_FOXY) {
                // Foxy leaps into the doorway once, then shakes aggressively on frames 4..6
                f = (raw_f < 4) ? raw_f : (4 + ((raw_f - 4) % 3));
            }
            AssetID jid = ASSET_JS_FREDDY_0;
            switch (s->killer) {
                case ANIM_BONNIE: jid = (AssetID)(ASSET_JS_BONNIE_0 + f); break;
                case ANIM_CHICA:  jid = (AssetID)(ASSET_JS_CHICA_0 + f);  break;
                case ANIM_FOXY:   jid = (AssetID)(ASSET_JS_FOXY_0 + f);   break;
                case ANIM_FREDDY:
                    jid = (s->power <= 0.0f)
                        ? (AssetID)(ASSET_JS_PO_FREDDY_0 + f)
                        : (AssetID)(ASSET_JS_FREDDY_0 + f);
                    break;
                case ANIM_GOLDEN_FREDDY:
                    jid = ASSET_JS_GOLDEN;
                    break;
                default: break;
            }

            if (!fb_blit_pan(fb, jid, 0)) {
                fb_fill(fb, ((s->now_ms / 45) % 2 == 0) ? COL_DARK_RED : COL_BLACK);
                draw_animatronic_silhouette(fb, s->killer, 80, 62, 4, true);
            }
            break;
        }

        case STATE_GAME_OVER: {
            if (s->state_elapsed_ms < 2200) {
                apply_original_static(fb, s->now_ms, 16);
            } else {
                int64_t fms = s->state_elapsed_ms - 2200;
                uint8_t fade = (fms >= 800) ? 255 : (uint8_t)((fms * 255) / 800);
                if (!fb_blit_pan_fade(fb, ASSET_GAME_OVER, 0, fade)) {
                    fb_fill(fb, COL_BLACK);
                    fb_text(fb, 26, 56, "GAME OVER", COL_RED, 2);
                }
            }
            break;
        }

        case STATE_WIN_6AM: {
            fb_fill(fb, COL_BLACK);
            uint8_t fade = calc_fade_255(s->state_elapsed_ms, 800, 6600, 7800);

            if (s->state_elapsed_ms >= 3400) {
                draw_6am_confetti(fb, s->state_elapsed_ms - 3400, fade);
            }

            int shift = 0;
            if (s->state_elapsed_ms >= 3400) {
                shift = 36;
            } else if (s->state_elapsed_ms > 1600) {
                shift = (int)(((s->state_elapsed_ms - 1600) * 36) / 1800);
            }

            if (g_assets[ASSET_6AM_5].pixels != NULL && g_assets[ASSET_6AM_6].pixels != NULL) {
                if (shift < 36) {
                    fb_blit_gray8_clipped(fb, ASSET_6AM_5, 40, 44 - shift, 44, 76, fade);
                }
                if (shift > 0) {
                    fb_blit_gray8_clipped(fb, ASSET_6AM_6, 40, 44 + 36 - shift, 44, 76, fade);
                }
                fb_blit_gray8_clipped(fb, ASSET_6AM_AM, 70, 44, 44, 76, fade);
            } else {
                fb_text(fb, 56, 56, (shift >= 18) ? "6 AM" : "5 AM", COL_WHITE, 2);
            }
            break;
        }

        case STATE_PAYCHECK: {
            AssetID pid = (s->night == 5) ? ASSET_END_NIGHT5
                        : ((s->night == 6) ? ASSET_END_NIGHT6 : ASSET_END_NIGHT7);
            uint8_t fade = calc_fade_255(s->state_elapsed_ms, 1500, 11500, 13000);
            if (!fb_blit_pan_fade(fb, pid, 0, fade)) {
                fb_fill(fb, COL_BLACK);
                fb_text(fb, (s->night >= 7) ? 65 : 35, 56,
                        (s->night >= 7) ? "FIRED" : "GOOD JOB! $120", COL_WHITE, 1);
            }
            break;
        }
    }

    if (s->show_vol_osd) {
        fb_rect(fb, 26, 24, 108, 17, COL_BLACK);
        fb_box(fb, 26, 24, 108, 17, COL_WHITE);
        char vbuf[20];
        if (s->audio_muted) {
            snprintf(vbuf, sizeof(vbuf), "AUDIO MUTED");
        } else {
            snprintf(vbuf, sizeof(vbuf), "VOL: %3u%%", (unsigned)s->volume_pct);
        }
        fb_text(fb, 33, 26, vbuf, s->audio_muted ? COL_RED : COL_YELLOW, 1);
        int bar_w = s->audio_muted ? 0 : ((int)s->volume_pct * 94) / 100;
        fb_rect(fb, 33, 35, 94, 3, COL_DARK_GRAY);
        if (bar_w > 0) {
            fb_rect(fb, 33, 35, bar_w, 3, COL_GREEN);
        }
    }
}

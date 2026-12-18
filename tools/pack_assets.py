"""Pack extracted original FNaF 1 graphics and sounds from FiveNightsatFreddys.exe into build/assets.bin (FNF1 format)."""
from __future__ import annotations

import argparse
import array
import io
import struct
import sys
import wave
from pathlib import Path

if sys.version_info < (3, 8):
    sys.exit("Error: Python 3.8 or newer is required.")

try:
    from PIL import Image, ImageChops
except ImportError:
    print("Error: Missing Pillow library. Install it first with:\n  pip install pillow")
    sys.exit(1)

RESAMPLE = getattr(Image, "Resampling", Image)  # Compatible with Pillow < 9.1 and >= 9.1

sys.path.insert(0, str(Path(__file__).resolve().parent))
from fnaf_exe_reader import (
    IMAGE_BANK_CHUNK_ID,
    SOUND_BANK_CHUNK_ID,
    find_chunk_offsets,
    load_image_bank,
    load_sound_bank,
)

MAGIC = b"FNF1"
VERSION = 1
COLORKEY_BE = 0x1FF8  # Big-endian RGB565(255, 0, 255)
AUDIO_SAMPLE_RATE = 16000
PHONE_SAMPLE_RATE = 8000
ASSET_FLAG_PCM16  = 0x0004
ASSET_FLAG_ADPCM4 = 0x0008

IMA_STEP_TABLE = (
    7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31, 34, 37, 41, 45,
    50, 55, 60, 66, 73, 80, 88, 97, 107, 118, 130, 143, 157, 173, 190, 209, 230,
    253, 279, 307, 337, 371, 408, 449, 494, 544, 598, 658, 724, 796, 876, 963,
    1060, 1166, 1282, 1411, 1552, 1707, 1878, 2066, 2272, 2499, 2749, 3024, 3327,
    3660, 4026, 4428, 4871, 5358, 5894, 6484, 7132, 7845, 8630, 9493, 10442, 11487,
    12635, 13899, 15289, 16818, 18500, 20350, 22385, 24623, 27086, 29794, 32767,
)
IMA_INDEX_TABLE = (-1, -1, -1, -1, 2, 4, 6, 8, -1, -1, -1, -1, 2, 4, 6, 8)

EXPECTED_SIGNATURES = {
    40:  (1600, 720),  # Dark Office
    432: (1280, 720),  # Title Freddy
    103: (223, 720),   # Left Door Closed
    119: (248, 720),   # Right Door Closed
    58:  (138, 196),   # Desk Fan
    13:  (1280, 720),  # TV Static
}

# Exact AssetID enum matching main/fnaf_assets.h
ASSETS = [
    # 0..3: Title Screen (160x128 with original Five Nights at Freddy's + New Game + Continue)
    (0,  "TITLE_0",  "160x128_title",  432),
    (1,  "TITLE_1",  "160x128_title",  441),
    (2,  "TITLE_2",  "160x128_title",  442),
    (3,  "TITLE_3",  "160x128_title",  443),

    # 4: Game Over (160x128 with original Game Over label)
    (4,  "GAME_OVER", "160x128_gameover", 359),

    # 5..9: Monitor flip frames (160x128, composited on dark)
    (5,  "MON_FLIP_0", "160x128_rgba_black", 145),
    (6,  "MON_FLIP_1", "160x128_rgba_black", 134),
    (7,  "MON_FLIP_2", "160x128_rgba_black", 138),
    (8,  "MON_FLIP_3", "160x128_rgba_black", 141),
    (9,  "MON_FLIP_4", "160x128_rgba_black", 143),

    # 10..17: Office panoramic backgrounds (240x128)
    (10, "OFFICE_DARK",             "240x128", 40),
    (11, "OFFICE_LEFT_EMPTY",       "240x128", 59),
    (12, "OFFICE_LEFT_BONNIE",      "240x128", 226),
    (13, "OFFICE_RIGHT_EMPTY",      "240x128", 128),
    (14, "OFFICE_RIGHT_CHICA",      "240x128", 228),
    (15, "OFFICE_POWER_OUT",        "240x128", 305),
    (16, "OFFICE_POWER_OUT_FREDDY", "240x128", 306),
    (17, "OFFICE_GOLDEN_FREDDY",    "240x128_gf", (40, 574)),

    # 18..23: Left Door animation frames (34x128, colorkey)
    (18, "LDOOR_0", "34x128_ck", 89),
    (19, "LDOOR_1", "34x128_ck", 90),
    (20, "LDOOR_2", "34x128_ck", 93),
    (21, "LDOOR_3", "34x128_ck", 96),
    (22, "LDOOR_4", "34x128_ck", 99),
    (23, "LDOOR_5", "34x128_ck", 103),

    # 24..29: Right Door animation frames (38x128, colorkey)
    (24, "RDOOR_0", "38x128_ck", 105),
    (25, "RDOOR_1", "38x128_ck", 107),
    (26, "RDOOR_2", "38x128_ck", 110),
    (27, "RDOOR_3", "38x128_ck", 113),
    (28, "RDOOR_4", "38x128_ck", 116),
    (29, "RDOOR_5", "38x128_ck", 119),

    # 30..36: CAM 1A Show Stage (200x128)
    (30, "CAM1A_NONE",        "200x128", 485),
    (31, "CAM1A_F",           "200x128", 225),
    (32, "CAM1A_FB",          "200x128", 224),
    (33, "CAM1A_FC",          "200x128", 69),
    (34, "CAM1A_FBC",         "200x128", 20),
    (35, "CAM1A_EASTER_STARE","200x128", 3),
    (36, "CAM1A_F_STARE",     "200x128", 356),

    # 37..40: CAM 1B Dining Area (200x128)
    (37, "CAM1B_EMPTY",  "200x128", 49),
    (38, "CAM1B_BONNIE", "200x128", 91),
    (39, "CAM1B_CHICA",  "200x128", 216),
    (40, "CAM1B_FREDDY", "200x128_freddy", (49, 493)),

    # 41..45: CAM 1C Pirate Cove (200x128)
    (41, "CAM1C_STAGE0",        "200x128", 67),
    (42, "CAM1C_STAGE1",        "200x128", 212),
    (43, "CAM1C_STAGE2",        "200x128", 339),
    (44, "CAM1C_EMPTY",         "200x128", 241),
    (45, "CAM1C_EASTER_ITS_ME", "200x128", 554),

    # 46..53: CAM 2A West Hall + 6 Foxy sprint frames (200x128)
    (46, "CAM2A_EMPTY",  "200x128", 45),
    (47, "CAM2A_BONNIE", "200x128", 207),
    (48, "CAM2A_FOXY_0", "200x128", 247),
    (49, "CAM2A_FOXY_1", "200x128", 285),
    (50, "CAM2A_FOXY_2", "200x128", 290),
    (51, "CAM2A_FOXY_3", "200x128", 303),
    (52, "CAM2A_FOXY_4", "200x128", 328),
    (53, "CAM2A_FOXY_5", "200x128", 332),

    # 54..56: CAM 2B West Hall Corner (200x128)
    (54, "CAM2B_EMPTY",     "200x128", 1),
    (55, "CAM2B_BONNIE",    "200x128", 189),
    (56, "CAM2B_EASTER_GF", "200x128", 541),

    # 57..58: CAM 3 Supply Closet (200x128)
    (57, "CAM3_EMPTY",  "200x128", 63),
    (58, "CAM3_BONNIE", "200x128", 191),

    # 59..62: CAM 4A East Hall (200x128)
    (59, "CAM4A_EMPTY",      "200x128", 68),
    (60, "CAM4A_CHICA",      "200x128", 222),
    (61, "CAM4A_FREDDY",     "200x128_freddy", (68, 488)),
    (62, "CAM4A_EASTER_CRY", "200x128", 555),

    # 63..65: CAM 4B East Hall Corner (200x128)
    (63, "CAM4B_EMPTY",  "200x128", 50),
    (64, "CAM4B_CHICA",  "200x128", 227),
    (65, "CAM4B_FREDDY", "200x128_freddy", (50, 487)),

    # 66..68: CAM 5 Backstage (200x128)
    (66, "CAM5_EMPTY",        "200x128", 84),
    (67, "CAM5_BONNIE",       "200x128", 206),
    (68, "CAM5_EASTER_STARE", "200x128", 355),

    # 69..71: CAM 7 Restrooms (200x128)
    (69, "CAM7_EMPTY",  "200x128", 42),
    (70, "CAM7_CHICA",  "200x128", 220),
    (71, "CAM7_FREDDY", "200x128_freddy", (42, 495)),

    # 72..78: Bonnie Jumpscare (160x128 center crop)
    (72, "JS_BONNIE_0", "160x128_crop", 292),
    (73, "JS_BONNIE_1", "160x128_crop", 294),
    (74, "JS_BONNIE_2", "160x128_crop", 295),
    (75, "JS_BONNIE_3", "160x128_crop", 297),
    (76, "JS_BONNIE_4", "160x128_crop", 299),
    (77, "JS_BONNIE_5", "160x128_crop", 301),
    (78, "JS_BONNIE_6", "160x128_crop", 304),

    # 79..85: Chica Jumpscare (160x128 center crop)
    (79, "JS_CHICA_0", "160x128_crop", 66),
    (80, "JS_CHICA_1", "160x128_crop", 229),
    (81, "JS_CHICA_2", "160x128_crop", 231),
    (82, "JS_CHICA_3", "160x128_crop", 233),
    (83, "JS_CHICA_4", "160x128_crop", 235),
    (84, "JS_CHICA_5", "160x128_crop", 237),
    (85, "JS_CHICA_6", "160x128_crop", 280),

    # 86..92: Freddy Jumpscare (160x128 center crop)
    (86, "JS_FREDDY_0", "160x128_crop", 491),
    (87, "JS_FREDDY_1", "160x128_crop", 494),
    (88, "JS_FREDDY_2", "160x128_crop", 497),
    (89, "JS_FREDDY_3", "160x128_crop", 501),
    (90, "JS_FREDDY_4", "160x128_crop", 506),
    (91, "JS_FREDDY_5", "160x128_crop", 511),
    (92, "JS_FREDDY_6", "160x128_crop", 518),

    # 93..99: Foxy Jumpscare (160x128 left-biased crop)
    (93, "JS_FOXY_0", "160x128_foxy", 397),
    (94, "JS_FOXY_1", "160x128_foxy", 399),
    (95, "JS_FOXY_2", "160x128_foxy", 401),
    (96, "JS_FOXY_3", "160x128_foxy", 404),
    (97, "JS_FOXY_4", "160x128_foxy", 407),
    (98, "JS_FOXY_5", "160x128_foxy", 410),
    (99, "JS_FOXY_6", "160x128_foxy", 413),

    # 100..106: Power-Out Freddy Jumpscare (160x128)
    (100, "JS_PO_FREDDY_0", "160x128_crop", 309),
    (101, "JS_PO_FREDDY_1", "160x128_crop", 312),
    (102, "JS_PO_FREDDY_2", "160x128_crop", 315),
    (103, "JS_PO_FREDDY_3", "160x128_crop", 318),
    (104, "JS_PO_FREDDY_4", "160x128_crop", 321),
    (105, "JS_PO_FREDDY_5", "160x128_crop", 324),
    (106, "JS_PO_FREDDY_6", "160x128_crop", 326),

    # 107: Golden Freddy Jumpscare (160x128)
    (107, "JS_GOLDEN", "160x128_crop", 549),

    # 108..115: Original FNaF 1 TV static frames (160x128, 8-bit grayscale)
    (108, "STATIC_0", "160x128_gray8", 13),
    (109, "STATIC_1", "160x128_gray8", 14),
    (110, "STATIC_2", "160x128_gray8", 15),
    (111, "STATIC_3", "160x128_gray8", 16),
    (112, "STATIC_4", "160x128_gray8", 17),
    (113, "STATIC_5", "160x128_gray8", 18),
    (114, "STATIC_6", "160x128_gray8", 19),
    (115, "STATIC_7", "160x128_gray8", 21),

    # 116..118: Original spinning desk fan patches (21x35 aligned on 240x128 office at 117, 54)
    (116, "FAN_0", "21x35_fan", 58),
    (117, "FAN_1", "21x35_fan", 60),
    (118, "FAN_2", "21x35_fan", 61),

    # 147..153: Newspaper, End-of-Night paychecks, and Hallucinations (160x128)
    (147, "NEWSPAPER",      "160x128", 575),
    (148, "END_NIGHT5",     "160x128", 211),
    (149, "END_NIGHT6",     "160x128", 523),
    (150, "END_NIGHT7",     "160x128", 524),
    (151, "HALLUC_FREDDY",  "160x128", 526),
    (152, "HALLUC_BONNIE0", "160x128", 546),
    (153, "HALLUC_BONNIE1", "160x128", 521),

    # 154..166: Warning, 6 AM rolling digits, Night Intro plates, Clock & Star icons (GRAY8 alpha)
    (154, "WARNING",       "144x38_white_gray8",      606),
    (155, "6AM_5",         "24x32_white_gray8_crisp", 351),
    (156, "6AM_6",         "24x32_white_gray8_crisp", 352),
    (157, "6AM_AM",        "50x32_white_gray8_crisp", 353),
    (158, "NIGHT_INTRO_1", "84x36_white_gray8",       454),
    (159, "NIGHT_INTRO_2", "84x36_white_gray8",       455),
    (160, "NIGHT_INTRO_3", "84x36_white_gray8",       473),
    (161, "NIGHT_INTRO_4", "84x36_white_gray8",       474),
    (162, "NIGHT_INTRO_5", "84x36_white_gray8",       475),
    (163, "NIGHT_INTRO_6", "84x36_white_gray8",       447),
    (164, "NIGHT_INTRO_7", "84x36_white_gray8",       539),
    (165, "CLOCK_ICON",    "14x14_alpha_gray8",       483),
    (166, "STAR_ICON",     "10x10_alpha_gray8",       433),

    # 167..170: Custom Night portraits (32x32 RGB565_BE)
    (167, "CN_FREDDY", "32x32_rgb565", 528),
    (168, "CN_BONNIE", "32x32_rgb565", 529),
    (169, "CN_CHICA",  "32x32_rgb565", 530),
    (170, "CN_FOXY",   "32x32_rgb565", 537),
]

# Exact audio AssetIDs matching main/fnaf_assets.h (24 short PCM16 SFX in PSRAM)
SOUNDS = [
    (120, "SND_DOOR_SLAM",     1.50, False, 4),   # SFXBible_12478
    (121, "SND_LIGHT_HUM",     2.50, True,  2),   # BallastHumMedium2
    (122, "SND_CAM_OPEN",      1.00, False, 7),   # CAMERA_VIDEO_LOA_60105303
    (123, "SND_CAM_CLOSE",     0.85, False, 8),   # put down
    (124, "SND_CAM_SWITCH",    0.25, False, 12),  # blip3
    (125, "SND_FOOTSTEPS",     2.20, False, 10),  # deep steps
    (126, "SND_FOXY_RUN",      2.60, False, 11),  # run
    (127, "SND_FOXY_KNOCK",    3.35, False, 28),  # knock2
    (128, "SND_FREDDY_LAUGH",  3.00, False, 57),  # Laugh_Giggle_Girl_1d
    (129, "SND_KITCHEN_POTS",  3.00, False, 17),  # OVEN-DRA_1_GEN-HDF18119
    (130, "SND_POWER_OUT",     4.50, False, 27),  # powerdown
    (132, "SND_JUMPSCARE",     2.20, False, 16),  # XSCREAM
    (133, "SND_JUMPSCARE_GF",  2.50, False, 47),  # XSCREAM2
    (134, "SND_6AM_CHIME",     4.50, False, 33),  # chimes 2
    (135, "SND_CHEER_6AM",     3.40, False, 34),  # CROWD_SMALL_CHIL_EC049202
    (136, "SND_BUTTON_LOCKED", 0.35, False, 5),   # error
    (137, "SND_NOSE_HONK",     0.50, False, 37),  # PartyFavorraspyPart_AC01__3
    (138, "SND_WINDOW_SCARE",  2.20, False, 32),  # windowscare
    (139, "SND_FAN_LOOP",      3.00, True,  3),   # Buzz_Fan_Florescent2
    (141, "SND_STATIC",        2.00, True,  21),  # static
    (171, "SND_BREATH",        1.80, False, 23),  # Vocals_Breaths_S_35972006
    (172, "SND_GARBLE",        1.50, False, 13),  # garble1
    (173, "SND_GF_GIGGLE",     1.50, False, 39),  # Laugh_Giggle_Girl_1
    (174, "SND_ROBOTVOICE",    1.30, False, 41),  # robotvoice
]

# Flash-streamed 4-bit IMA-ADPCM tracks (0 B PSRAM): (asset_id, name, target_sr, exe_handle)
ADPCM_STREAMS = [
    (142, "PHONE_NIGHT1",       8000, 42),  # voiceover1c
    (143, "PHONE_NIGHT2",       8000, 43),  # voiceover2a
    (144, "PHONE_NIGHT3",       8000, 44),  # voiceover3
    (145, "PHONE_NIGHT4",       8000, 45),  # voiceover4
    (146, "PHONE_NIGHT5",       8000, 46),  # voiceover5
    (131, "SND_FREDDY_MUSIC",  16000, 31),  # music box (full 61.64 s Toreador March)
    (140, "SND_TITLE_MUSIC",   16000, 36),  # darkness music (full 62.35 s Menu theme)
    (175, "STREAM_AMBIENCE",    8000, 29),  # ambience2 (60s)
    (176, "STREAM_EERIE",       8000, 38),  # EerieAmbienceLargeSca_MV005 (114.8s)
    (177, "STREAM_PIRATE_SONG", 8000, 22),  # pirate song2 (9.7s)
    (178, "STREAM_CIRCUS",      8000, 30),  # circus (22.1s)
]


def extract_white_text_rgba(im: Image.Image, target_size: tuple[int, int]) -> Image.Image:
    """Convert original FNaF gray-matted white UI text sprite into clean white RGBA."""
    gray = im.convert("L")
    alpha = gray.point(lambda p: 0 if p < 165 else min(255, (p - 165) * 3))
    alpha = alpha.resize(target_size, RESAMPLE.LANCZOS)
    out = Image.new("RGBA", target_size, (255, 255, 255, 255))
    out.putalpha(alpha)
    return out


def compose_title_frame(imgs: dict[int, Image.Image], bg_handle: int) -> Image.Image:
    """Compose authentic PC FNaF 1 title screen: Freddy on right, original logo + menu on left."""
    bg = imgs[bg_handle].convert("RGB").resize((160, 128), RESAMPLE.LANCZOS).convert("RGBA")
    logo = extract_white_text_rgba(imgs[445], (54, 57))
    new_g = extract_white_text_rgba(imgs[449], (60, 10))
    cont = extract_white_text_rgba(imgs[450], (60, 10))

    bg.alpha_composite(logo, (10, 6))
    bg.alpha_composite(new_g, (20, 74))
    bg.alpha_composite(cont, (20, 90))
    return bg.convert("RGB")


def compose_gameover_frame(imgs: dict[int, Image.Image], bg_handle: int) -> Image.Image:
    bg = imgs[bg_handle].convert("RGB").resize((160, 128), RESAMPLE.LANCZOS).convert("RGBA")
    go_txt = extract_white_text_rgba(imgs[472], (76, 10))
    bg.alpha_composite(go_txt, (42, 110))
    return bg.convert("RGB")


def crop_aspect_resize(im: Image.Image, target_w: int, target_h: int, x_bias: float = 0.5) -> Image.Image:
    rgb = im.convert("RGB")
    sw, sh = rgb.size
    target_ratio = target_w / target_h
    src_ratio = sw / sh
    if src_ratio > target_ratio:
        new_w = int(round(sh * target_ratio))
        left = int(round((sw - new_w) * x_bias))
        rgb = rgb.crop((left, 0, left + new_w, sh))
    elif src_ratio < target_ratio:
        new_h = int(round(sw / target_ratio))
        top = int(round((sh - new_h) * 0.5))
        rgb = rgb.crop((0, top, sw, top + new_h))
    return rgb.resize((target_w, target_h), RESAMPLE.LANCZOS)


def encode_rgb565_be(im: Image.Image, colorkey: bool = False) -> bytes:
    w, h = im.size
    out = bytearray(w * h * 2)
    idx = 0
    if colorkey:
        rgba = im.convert("RGBA")
        px = rgba.load()
        for y in range(h):
            for x in range(w):
                r, g, b, a = px[x, y]
                if a < 128:
                    val_be = COLORKEY_BE
                else:
                    val = ((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3)
                    val_be = ((val & 0xFF) << 8) | (val >> 8)
                    if val_be == COLORKEY_BE:
                        val_be ^= 0x0100
                out[idx] = val_be & 0xFF
                out[idx + 1] = (val_be >> 8) & 0xFF
                idx += 2
    else:
        rgb = im.convert("RGB")
        px = rgb.load()
        for y in range(h):
            for x in range(w):
                r, g, b = px[x, y]
                val = ((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3)
                out[idx] = (val >> 8) & 0xFF
                out[idx + 1] = val & 0xFF
                idx += 2
    return bytes(out)


def parse_wh_prefix(mode: str) -> tuple[int, int]:
    dim = mode.split("_", 1)[0]
    w_str, h_str = dim.split("x", 1)
    return int(w_str), int(h_str)


def mode_target_spec(mode: str) -> tuple[int, int, int]:
    if mode.endswith("_gray8") or mode.endswith("_white_gray8_crisp"):
        w, h = parse_wh_prefix(mode)
        return w, h, 2
    if mode.startswith("160x128_gray8"):
        return 160, 128, 2
    if mode.startswith("160x128"):
        return 160, 128, 0
    if mode.startswith("200x128"):
        return 200, 128, 0
    if mode.startswith("240x128"):
        return 240, 128, 0
    if mode == "34x128_ck":
        return 34, 128, 1
    if mode == "38x128_ck":
        return 38, 128, 1
    if mode == "21x35_fan":
        return 21, 35, 0
    if mode.endswith("_rgb565"):
        w, h = parse_wh_prefix(mode)
        return w, h, 0
    raise ValueError(f"Unknown mode: {mode}")


def render_override(img_path: Path, mode: str) -> tuple[int, int, int, bytes]:
    w, h, flags = mode_target_spec(mode)
    with Image.open(img_path) as im:
        if flags == 2:
            if mode.endswith("_alpha_gray8"):
                out = im.convert("RGBA").getchannel("A").resize((w, h), RESAMPLE.LANCZOS)
            elif mode.endswith("_white_gray8"):
                out = im.convert("L").resize((w, h), RESAMPLE.LANCZOS)
            else:
                out = im.convert("L").resize((w, h), RESAMPLE.NEAREST)
            return w, h, 2, out.tobytes()
        if flags == 1:
            out = im.convert("RGBA").resize((w, h), RESAMPLE.BILINEAR)
            return w, h, 1, encode_rgb565_be(out, colorkey=True)
        out = im.convert("RGB").resize((w, h), RESAMPLE.LANCZOS)
        return w, h, 0, encode_rgb565_be(out, colorkey=False)


def find_override_file(override_dir: Path | None, name: str, exts: tuple[str, ...] = (".png", ".jpg", ".jpeg", ".bmp")) -> Path | None:
    if not override_dir or not override_dir.is_dir():
        return None
    for ext in exts:
        cand = override_dir / f"{name}{ext}"
        if cand.is_file():
            return cand
    return None


def _decode_pcm_mono(raw: bytes, ch: int, sw: int) -> list[int]:
    """Decode little-endian 8/16/24-bit WAV frame bytes to mono signed 16-bit samples."""
    frame_bytes = ch * sw
    actual_frames = len(raw) // frame_bytes if frame_bytes > 0 else 0
    if actual_frames == 0:
        return []
    raw = raw[: actual_frames * frame_bytes]

    if sw == 1:
        if ch == 1:
            return [(b - 128) * 256 for b in raw]
        return [
            sum((raw[i * ch + c] - 128) * 256 for c in range(ch)) // ch
            for i in range(actual_frames)
        ]
    if sw == 2:
        vals = array.array("h")
        vals.frombytes(raw)
        if sys.byteorder != "little":
            vals.byteswap()
        if ch == 1:
            return list(vals)
        if ch == 2:
            return [(vals[i] + vals[i + 1]) >> 1 for i in range(0, len(vals) - 1, 2)]
        return [
            sum(vals[i * ch + c] for c in range(ch)) // ch
            for i in range(actual_frames)
        ]
    if sw == 3:
        mono: list[int] = []
        for i in range(actual_frames):
            acc = 0
            base = i * frame_bytes
            for c in range(ch):
                b0, b1, b2 = raw[base + c * 3 : base + c * 3 + 3]
                v = b0 | (b1 << 8) | (b2 << 16)
                if v & 0x800000:
                    v -= 0x1000000
                acc += v >> 8
            mono.append(acc // ch)
        return mono
    raise ValueError(f"Unsupported WAV sample width: {sw * 8}-bit")


def _resample_mono(mono: list[int], target_n: int) -> list[int]:
    """Resample mono samples: linear interpolation for ratio < 2.0, box-decimation otherwise."""
    n_in = len(mono)
    ratio = n_in / target_n
    if abs(ratio - 1.0) < 1e-3:
        out = mono[:target_n]
        if len(out) < target_n:
            out.extend([0] * (target_n - len(out)))
        return out
    if ratio < 2.0:
        step = (n_in - 1) / max(1, target_n - 1)
        out = [0] * target_n
        for i in range(target_n):
            pos = i * step
            idx = int(pos)
            frac = pos - idx
            s0 = mono[idx]
            s1 = mono[idx + 1] if idx + 1 < n_in else s0
            out[i] = int(s0 + (s1 - s0) * frac)
        return out
    half_win = max(1, int(ratio // 2))
    out = [0] * target_n
    for i in range(target_n):
        c = int(i * ratio)
        lo = max(0, c - half_win)
        hi = min(n_in, c + half_win + 1)
        out[i] = sum(mono[lo:hi]) // (hi - lo)
    return out


def encode_wav_pcm16(wav_bytes: bytes, max_sec: float, is_loop: bool) -> bytes:
    """Decode WAV (8/16/24-bit, mono/stereo), mix to mono, resample to 16 kHz int16."""
    with wave.open(io.BytesIO(wav_bytes), "rb") as w:
        ch = w.getnchannels()
        sw = w.getsampwidth()
        sr = w.getframerate()
        nframes = w.getnframes()
        need_sec = max_sec + (0.06 if is_loop else 0.0)
        read_frames = min(nframes, int(sr * need_sec))
        raw = w.readframes(read_frames)

    mono = _decode_pcm_mono(raw, ch, sw)
    if not mono:
        return b""

    target_n = max(1, int(round(len(mono) * AUDIO_SAMPLE_RATE / sr)))
    resamp = mono if sr == AUDIO_SAMPLE_RATE else _resample_mono(mono, target_n)

    if is_loop and len(resamp) > 1600:
        xf = min(960, len(resamp) // 4)
        body_len = len(resamp) - xf
        for i in range(xf):
            a = i / xf
            resamp[i] = int(resamp[i] * a + resamp[body_len + i] * (1.0 - a))
        resamp = resamp[:body_len]
    elif not is_loop and nframes > read_frames and len(resamp) > 160:
        fade = 128
        start = len(resamp) - fade
        for i in range(fade):
            resamp[start + i] = int(resamp[start + i] * (fade - 1 - i) / fade)

    out = array.array("h", (max(-32767, min(32767, s)) for s in resamp))
    if sys.byteorder != "little":
        out.byteswap()
    return out.tobytes()


def encode_wav_adpcm4(wav_bytes: bytes, target_sr: int = PHONE_SAMPLE_RATE) -> bytes:
    """Decode WAV (mono/stereo, 8/16/24-bit), resample cleanly to target_sr, and encode 4-bit IMA-ADPCM."""
    with wave.open(io.BytesIO(wav_bytes), "rb") as w:
        ch = w.getnchannels()
        sw = w.getsampwidth()
        sr = w.getframerate()
        nframes = w.getnframes()
        raw = w.readframes(nframes)

    mono = _decode_pcm_mono(raw, ch, sw)
    if not mono:
        return b""

    target_n = max(2, int(round(len(mono) * target_sr / sr)))
    if target_n & 1:
        target_n += 1
    samples = _resample_mono(mono, target_n)

    peak = max(abs(min(samples)), abs(max(samples)))
    if 0 < peak < 26000:
        gain_q8 = min(2048, (28800 << 8) // peak)
        samples = [max(-32767, min(32767, (s * gain_q8) >> 8)) for s in samples]

    step_table = IMA_STEP_TABLE
    index_table = IMA_INDEX_TABLE
    pred = 0
    idx = 0
    out = bytearray(target_n >> 1)
    out_i = 0

    for i in range(0, target_n, 2):
        # Low nibble (sample 0)
        s0 = samples[i]
        diff = s0 - pred
        nib0 = 8 if diff < 0 else 0
        if nib0:
            diff = -diff
        step = step_table[idx]
        delta = step >> 3
        if diff >= step:
            nib0 |= 4
            diff -= step
            delta += step
        step >>= 1
        if diff >= step:
            nib0 |= 2
            diff -= step
            delta += step
        step >>= 1
        if diff >= step:
            nib0 |= 1
            delta += step
        pred = pred - delta if (nib0 & 8) else pred + delta
        if pred > 32767:
            pred = 32767
        elif pred < -32768:
            pred = -32768
        idx += index_table[nib0]
        if idx < 0:
            idx = 0
        elif idx > 88:
            idx = 88

        # High nibble (sample 1)
        s1 = samples[i + 1]
        diff = s1 - pred
        nib1 = 8 if diff < 0 else 0
        if nib1:
            diff = -diff
        step = step_table[idx]
        delta = step >> 3
        if diff >= step:
            nib1 |= 4
            diff -= step
            delta += step
        step >>= 1
        if diff >= step:
            nib1 |= 2
            diff -= step
            delta += step
        step >>= 1
        if diff >= step:
            nib1 |= 1
            delta += step
        pred = pred - delta if (nib1 & 8) else pred + delta
        if pred > 32767:
            pred = 32767
        elif pred < -32768:
            pred = -32768
        idx += index_table[nib1]
        if idx < 0:
            idx = 0
        elif idx > 88:
            idx = 88

        out[out_i] = nib0 | (nib1 << 4)
        out_i += 1

    return bytes(out)


def resize_preserve_eyes(empty_im: Image.Image, freddy_im: Image.Image, w: int = 200, h: int = 128) -> Image.Image:
    """Downscale Freddy camera frame while preserving his tiny glowing pinpoint eyes."""
    ie = empty_im.convert("RGB")
    if_ = freddy_im.convert("RGB")
    sw, sh = if_.size
    diff = ImageChops.difference(ie, if_).convert("L")
    base = if_.resize((w, h), RESAMPLE.LANCZOS)
    bpx = base.load()
    dpx = diff.load()
    fpx = if_.load()
    epx = ie.load()
    peaks: list[tuple[int, int]] = []
    for dy in range(h):
        y0 = int(dy * sh / h)
        y1 = min(sh, int((dy + 1) * sh / h) + 1)
        for dx in range(w):
            x0 = int(dx * sw / w)
            x1 = min(sw, int((dx + 1) * sw / w) + 1)
            found = False
            for sy in range(y0, y1):
                for sx in range(x0, x1):
                    if dpx[sx, sy] > 90:
                        r, g, b = fpx[sx, sy]
                        lum = (r * 3 + g * 6 + b) // 10
                        er, eg, eb = epx[sx, sy]
                        elum = (er * 3 + eg * 6 + eb) // 10
                        if lum > 150 and lum - elum > 80:
                            found = True
                            break
                if found:
                    break
            if found:
                bpx[dx, dy] = (255, 255, 255)
                peaks.append((dx, dy))
    # For distant rooms (1-px wide eyes), add a subtle vertical dot below so both eyes read on 1.8" LCD
    if len(peaks) <= 4:
        for dx, dy in peaks:
            if dy + 1 < h and (dx, dy + 1) not in peaks:
                r, g, b = bpx[dx, dy + 1]
                bpx[dx, dy + 1] = (max(r, 150), max(g, 150), max(b, 150))
    return base


def render_asset(imgs: dict[int, Image.Image], mode: str, handle) -> tuple[int, int, int, bytes]:
    if mode == "160x128_title":
        im = compose_title_frame(imgs, handle)
        return 160, 128, 0, encode_rgb565_be(im, colorkey=False)
    if mode == "160x128_gameover":
        im = compose_gameover_frame(imgs, handle)
        return 160, 128, 0, encode_rgb565_be(im, colorkey=False)
    if mode == "160x128_gray8":
        im = imgs[handle].convert("L").resize((160, 128), RESAMPLE.NEAREST)
        return 160, 128, 2, im.tobytes()
    if mode == "160x128":
        im = imgs[handle].convert("RGB").resize((160, 128), RESAMPLE.LANCZOS)
        return 160, 128, 0, encode_rgb565_be(im, colorkey=False)
    if mode == "160x128_crop":
        im = crop_aspect_resize(imgs[handle], 160, 128, x_bias=0.5)
        return 160, 128, 0, encode_rgb565_be(im, colorkey=False)
    if mode == "160x128_foxy":
        im = crop_aspect_resize(imgs[handle], 160, 128, x_bias=0.06)
        return 160, 128, 0, encode_rgb565_be(im, colorkey=False)
    if mode == "160x128_rgba_black":
        bg = Image.new("RGBA", imgs[handle].size, (0, 0, 0, 255))
        bg.alpha_composite(imgs[handle].convert("RGBA"))
        im = bg.convert("RGB").resize((160, 128), RESAMPLE.LANCZOS)
        return 160, 128, 0, encode_rgb565_be(im, colorkey=False)
    if mode == "200x128":
        im = imgs[handle].convert("RGB").resize((200, 128), RESAMPLE.LANCZOS)
        return 200, 128, 0, encode_rgb565_be(im, colorkey=False)
    if mode == "200x128_freddy":
        empty_h, freddy_h = handle
        im = resize_preserve_eyes(imgs[empty_h], imgs[freddy_h], 200, 128)
        return 200, 128, 0, encode_rgb565_be(im, colorkey=False)
    if mode == "240x128":
        im = imgs[handle].convert("RGB").resize((240, 128), RESAMPLE.LANCZOS)
        return 240, 128, 0, encode_rgb565_be(im, colorkey=False)
    if mode == "240x128_gf":
        off_h, gf_h = handle
        comp = imgs[off_h].convert("RGBA")
        comp.alpha_composite(imgs[gf_h].convert("RGBA"), (430, 199))
        im = comp.convert("RGB").resize((240, 128), RESAMPLE.LANCZOS)
        return 240, 128, 0, encode_rgb565_be(im, colorkey=False)
    if mode == "34x128_ck":
        im = imgs[handle].convert("RGBA").resize((34, 128), RESAMPLE.BILINEAR)
        return 34, 128, 1, encode_rgb565_be(im, colorkey=True)
    if mode == "38x128_ck":
        im = imgs[handle].convert("RGBA").resize((38, 128), RESAMPLE.BILINEAR)
        return 38, 128, 1, encode_rgb565_be(im, colorkey=True)
    if mode == "21x35_fan":
        comp = imgs[40].convert("RGB").copy()
        comp.paste(imgs[handle].convert("RGB"), (780, 303))
        patch = comp.resize((240, 128), RESAMPLE.LANCZOS).crop((117, 54, 138, 89))
        return 21, 35, 0, encode_rgb565_be(patch, colorkey=False)
    if mode.endswith("_white_gray8_crisp"):
        w, h = parse_wh_prefix(mode)
        gray = imgs[handle].convert("L").point(lambda p: 0 if p < 165 else min(255, (p - 165) * 3))
        out = gray.resize((w, h), RESAMPLE.NEAREST)
        return w, h, 2, out.tobytes()
    if mode.endswith("_white_gray8"):
        w, h = parse_wh_prefix(mode)
        gray = imgs[handle].convert("L").point(lambda p: 0 if p < 165 else min(255, (p - 165) * 3))
        out = gray.resize((w, h), RESAMPLE.LANCZOS)
        return w, h, 2, out.tobytes()
    if mode.endswith("_alpha_gray8"):
        w, h = parse_wh_prefix(mode)
        alpha = imgs[handle].convert("RGBA").getchannel("A").resize((w, h), RESAMPLE.LANCZOS)
        return w, h, 2, alpha.tobytes()
    if mode.endswith("_rgb565"):
        w, h = parse_wh_prefix(mode)
        im = imgs[handle].convert("RGB").resize((w, h), RESAMPLE.LANCZOS)
        return w, h, 0, encode_rgb565_be(im, colorkey=False)
    raise ValueError(f"Unknown mode: {mode}")


def pick_exe_via_gui() -> Path | None:
    try:
        import tkinter as tk
        from tkinter import filedialog
        root = tk.Tk()
        try:
            root.withdraw()
            root.attributes("-topmost", True)
            selected = filedialog.askopenfilename(
                title="Select FiveNightsatFreddys.exe (PC v1.132)",
                filetypes=[("FNaF 1 Executable", "*.exe"), ("All files", "*.*")],
            )
        finally:
            root.destroy()
        return Path(selected) if selected else None
    except Exception:
        return None


def validate_fnaf_bank(imgs: dict[int, Image.Image]) -> None:
    for h, expected_sz in EXPECTED_SIGNATURES.items():
        if h not in imgs or imgs[h].size != expected_sz:
            got = imgs[h].size if h in imgs else "missing"
            raise RuntimeError(
                f"Incompatible executable (handle {h}: expected {expected_sz}, got {got}).\n"
                "Expected PC Five Nights at Freddy's v1.132 (605 images)."
            )
    needed = {445, 449, 450, 472}
    for _, _, _, handle in ASSETS:
        if isinstance(handle, tuple):
            needed.update(handle)
        else:
            needed.add(handle)
    missing = sorted(h for h in needed if h not in imgs)
    if missing:
        raise RuntimeError(
            f"Missing expected image handle(s) {missing[:8]}...\n"
            "Expected PC Five Nights at Freddy's v1.132 (605 images)."
        )


def main():
    parser = argparse.ArgumentParser(
        description="Pack FNaF 1 PC v1.132 assets into build/assets.bin (FNF1 format)."
    )
    parser.add_argument("exe_path", nargs="?", help="Path to FiveNightsatFreddys.exe (opens file picker if omitted)")
    parser.add_argument(
        "--out",
        default=str(Path(__file__).resolve().parent.parent / "build" / "assets.bin"),
        help="Output binary path (default: build/assets.bin)",
    )
    parser.add_argument(
        "--override-dir",
        default=None,
        help="Optional folder of custom <ASSET_NAME>.png overrides (e.g., FAN_0.png, OFFICE_DARK.png)",
    )
    args = parser.parse_args()

    exe_path = Path(args.exe_path) if args.exe_path else pick_exe_via_gui()
    if exe_path is None:
        print("Usage: python tools/pack_assets.py <path/to/FiveNightsatFreddys.exe> [--out build/assets.bin] [--override-dir custom_assets]")
        sys.exit(1)
    if not exe_path.is_file():
        print(f"Error: File not found: {exe_path}")
        sys.exit(1)

    out_path = Path(args.out)
    out_path.parent.mkdir(parents=True, exist_ok=True)
    override_dir = Path(args.override_dir) if args.override_dir else None

    print(f"Reading image and sound banks from {exe_path}...")
    try:
        needed_imgs = set(EXPECTED_SIGNATURES) | {445, 449, 450, 472}
        for _, _, _, handle in ASSETS:
            if isinstance(handle, tuple):
                needed_imgs.update(handle)
            else:
                needed_imgs.add(handle)
        offsets = find_chunk_offsets(exe_path, (IMAGE_BANK_CHUNK_ID, SOUND_BANK_CHUNK_ID))
        imgs = load_image_bank(
            exe_path,
            min_width=20,
            min_height=20,
            wanted_handles=needed_imgs,
            bank_off=offsets[IMAGE_BANK_CHUNK_ID],
        )
        validate_fnaf_bank(imgs)
        wanted_sfx = {handle for _, _, _, _, handle in SOUNDS} | {handle for _, _, _, handle in ADPCM_STREAMS}
        sounds = load_sound_bank(
            exe_path,
            wanted_handles=wanted_sfx,
            bank_off=offsets[SOUND_BANK_CHUNK_ID],
        )
        missing_sfx = sorted(h for h in wanted_sfx if h not in sounds)
        if missing_sfx:
            raise RuntimeError(f"Missing expected sound handle(s): {missing_sfx}")
    except Exception as exc:
        print(f"Error: {exc}")
        sys.exit(1)

    count = len(ASSETS) + len(SOUNDS) + len(ADPCM_STREAMS)
    header_size = 8 + count * 16
    payload = bytearray()
    entries = []
    override_count = 0
    psram_bytes = 0

    for asset_id, name, mode, handle in ASSETS:
        ov_file = find_override_file(override_dir, name)
        if ov_file is not None:
            print(f"  [OVERRIDE] {name} <- {ov_file.name}")
            w, h, flags, pix_bytes = render_override(ov_file, mode)
            override_count += 1
        else:
            w, h, flags, pix_bytes = render_asset(imgs, mode, handle)
        offset = header_size + len(payload)
        entries.append((asset_id, w, h, flags, offset, len(pix_bytes)))
        payload.extend(pix_bytes)
        psram_bytes += len(pix_bytes)

    for asset_id, name, max_sec, is_loop, handle in SOUNDS:
        ov_wav = find_override_file(override_dir, name, exts=(".wav",))
        if ov_wav is not None:
            print(f"  [OVERRIDE WAV] {name} <- {ov_wav.name}")
            wav_bytes = ov_wav.read_bytes()
            override_count += 1
        else:
            _, wav_bytes = sounds[handle]
        pcm_bytes = encode_wav_pcm16(wav_bytes, max_sec, is_loop)
        offset = header_size + len(payload)
        entries.append((asset_id, AUDIO_SAMPLE_RATE, 1, ASSET_FLAG_PCM16, offset, len(pcm_bytes)))
        payload.extend(pcm_bytes)
        psram_bytes += len(pcm_bytes)

    for asset_id, name, target_sr, handle in ADPCM_STREAMS:
        ov_wav = find_override_file(override_dir, name, exts=(".wav",))
        if ov_wav is not None:
            print(f"  [OVERRIDE WAV] {name} <- {ov_wav.name}")
            wav_bytes = ov_wav.read_bytes()
            override_count += 1
        else:
            _, wav_bytes = sounds[handle]
        adpcm_bytes = encode_wav_adpcm4(wav_bytes, target_sr)
        offset = header_size + len(payload)
        entries.append((asset_id, target_sr, 1, ASSET_FLAG_ADPCM4, offset, len(adpcm_bytes)))
        payload.extend(adpcm_bytes)

    blob = bytearray()
    blob.extend(struct.pack("<4sHH", MAGIC, VERSION, count))
    for asset_id, w, h, flags, offset, bsz in entries:
        blob.extend(struct.pack("<HHHHII", asset_id, w, h, flags, offset, bsz))
    blob.extend(payload)

    total_kb = len(blob) / 1024
    total_mb = total_kb / 1024
    psram_mb = psram_bytes / (1024 * 1024)
    if psram_mb >= 7.5:
        print(f"Error: PSRAM footprint ({psram_mb:.2f} MB) exceeds 7.5 MB safety limit! Output not written.")
        sys.exit(1)
    if total_mb >= 13.5:
        print(f"Error: Flash pack size ({total_mb:.2f} MB) exceeds 13.5 MB partition safety limit! Output not written.")
        sys.exit(1)

    out_path.write_bytes(blob)
    print(f"Packed {count} assets ({len(ASSETS)} graphics, {len(SOUNDS)} sounds, {len(ADPCM_STREAMS)} ADPCM streams, {override_count} override(s)) into {out_path}")
    print(f"PSRAM footprint: {psram_mb:.2f} MB | Flash assets.bin size: {len(blob)} bytes ({total_kb:.1f} KB / {total_mb:.2f} MB)")


if __name__ == "__main__":
    main()

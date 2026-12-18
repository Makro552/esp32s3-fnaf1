"""Read Clickteam Fusion 2.5 unencrypted Image (0x6666) & Sound (0x6668) Banks from FiveNightsatFreddys.exe."""
from __future__ import annotations

import mmap
import struct
import zlib
from pathlib import Path
from PIL import Image

IMAGE_BANK_CHUNK_ID = 0x6666
SOUND_BANK_CHUNK_ID = 0x6668


def find_chunk_offsets(exe_path: Path | str, chunk_ids: set[int] | tuple[int, ...]) -> dict[int, int]:
    """Locate one or more CTF2.5 bank chunk offsets in a single zero-copy mmap scan."""
    wanted = set(chunk_ids)
    found: dict[int, int] = {}
    with open(exe_path, "rb") as f:
        f.seek(0, 2)
        size = f.tell()
        if size < 0x40:
            raise RuntimeError("Not a valid Windows .exe file")
        with mmap.mmap(f.fileno(), 0, access=mmap.ACCESS_READ) as data:
            if data[:2] != b"MZ":
                raise RuntimeError("Not a valid Windows .exe file")
            # Skip PE sections so we don't match literal "PAMU" strings in the runtime binary
            pe_off = struct.unpack_from("<I", data, 0x3C)[0]
            if pe_off + 24 > size or data[pe_off : pe_off + 4] != b"PE\x00\x00":
                raise RuntimeError("Not a valid PE executable")
            num_sec = struct.unpack_from("<H", data, pe_off + 6)[0]
            opt_sz = struct.unpack_from("<H", data, pe_off + 20)[0]
            sec_off = pe_off + 24 + opt_sz
            if sec_off + num_sec * 40 > size:
                raise RuntimeError("Corrupt PE section table")
            end_of_pe = 0
            for i in range(num_sec):
                raw_sz, raw_ptr = struct.unpack_from("<II", data, sec_off + i * 40 + 16)
                end_of_pe = max(end_of_pe, raw_ptr + raw_sz)

            pos = data.find(b"PAMU", end_of_pe)
            if pos < 0:
                raise RuntimeError("PAMU header not found in executable overlay")
            pos += 16
            while pos + 8 <= size:
                cid, _cflag, csize = struct.unpack_from("<HHI", data, pos)
                if cid in wanted:
                    found[cid] = pos + 8
                    if len(found) == len(wanted):
                        return found
                if cid == 0x7F7F:
                    break
                pos += 8 + csize
    missing = ", ".join(f"0x{cid:04X}" for cid in sorted(wanted - found.keys()))
    raise RuntimeError(f"Chunk ({missing}) not found")


def find_chunk_offset(exe_path: Path | str, chunk_id: int) -> int:
    return find_chunk_offsets(exe_path, (chunk_id,))[chunk_id]


def find_image_bank_offset(exe_path: Path | str) -> int:
    return find_chunk_offset(exe_path, IMAGE_BANK_CHUNK_ID)


def decode_ctf_image(dec: bytes) -> tuple[int, Image.Image]:
    """Decode one decompressed CTF2.5 gmode=4 image into a Pillow RGB/RGBA Image."""
    chk, refs, dsz, w, h, gmode, flags, pad, hx, hy, ax, ay, trans = struct.unpack_from(
        "<IIIHHBBHhhhhI", dec, 0
    )
    if gmode != 4:
        raise ValueError(f"Unsupported gmode={gmode}")

    has_alpha = bool(flags & 0x10)
    rgb_row_bytes = (w + (w & 1)) * 3
    rgb_total = h * rgb_row_bytes
    pix = memoryview(dec)[32 : 32 + dsz]

    # Fast BGR -> RGB extraction via Pillow raw decoder with row stride
    rgb_img = Image.frombuffer(
        "RGB", (w, h), bytes(pix[:rgb_total]), "raw", "BGR", rgb_row_bytes, 1
    )

    if not has_alpha:
        return h, rgb_img

    alpha_row_bytes = (w + 3) & ~3
    alpha_bytes = bytes(pix[rgb_total : rgb_total + h * alpha_row_bytes])
    alpha_img = Image.frombuffer(
        "L", (w, h), alpha_bytes, "raw", "L", alpha_row_bytes, 1
    )
    rgba = rgb_img.convert("RGBA")
    rgba.putalpha(alpha_img)
    return h, rgba


def load_image_bank(
    exe_path: Path | str,
    min_width: int = 1,
    min_height: int = 1,
    wanted_handles: set[int] | None = None,
    bank_off: int | None = None,
) -> dict[int, Image.Image]:
    exe_path = Path(exe_path)
    if bank_off is None:
        bank_off = find_image_bank_offset(exe_path)
    images: dict[int, Image.Image] = {}

    with open(exe_path, "rb") as f:
        f.seek(bank_off)
        count = struct.unpack("<I", f.read(4))[0]
        for _ in range(count):
            hdr = f.read(12)
            if len(hdr) < 12:
                break
            handle, dlen, clen = struct.unpack("<III", hdr)
            if wanted_handles is not None and handle not in wanted_handles:
                f.seek(clen, 1)
                continue
            zdata = f.read(clen)
            dec = zlib.decompress(zdata)
            w, h = struct.unpack_from("<HH", dec, 12)
            if w >= min_width and h >= min_height:
                _, img = decode_ctf_image(dec)
                images[handle] = img
    return images


def load_sound_bank(
    exe_path: Path | str,
    wanted_handles: set[int] | None = None,
    bank_off: int | None = None,
) -> dict[int, tuple[str, bytes]]:
    exe_path = Path(exe_path)
    if bank_off is None:
        bank_off = find_chunk_offset(exe_path, SOUND_BANK_CHUNK_ID)
    sounds: dict[int, tuple[str, bytes]] = {}

    with open(exe_path, "rb") as f:
        f.seek(bank_off)
        count = struct.unpack("<I", f.read(4))[0]
        for _ in range(count):
            hdr = f.read(32)
            if len(hdr) < 32:
                break
            handle, chk, refs, dlen, flags, res, namelen, clen = struct.unpack("<IIIIIIII", hdr)
            disk_sz = dlen if (flags & 0x20) else clen
            if wanted_handles is not None and handle not in wanted_handles:
                f.seek(disk_sz, 1)
                continue
            payload = f.read(disk_sz)
            raw = payload if (flags & 0x20) else zlib.decompress(payload)
            name_bytes = namelen * 2
            name = raw[:name_bytes].decode("utf-16le", errors="replace").rstrip("\x00")
            sounds[handle] = (name, raw[name_bytes:])
    return sounds

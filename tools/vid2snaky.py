import os
import sys
import struct
import subprocess
import array
import zlib

SCRIPT_DIR = os.path.dirname(os.path.abspath(__file__))
if SCRIPT_DIR not in sys.path:
    sys.path.insert(0, SCRIPT_DIR)

from ogg2adp import find_ffmpeg, encode_channel

try:
    import numpy as np
    HAS_NUMPY = True
except ImportError:
    HAS_NUMPY = False


FORMAT_MAP = {
    "rgb565": 0,
    "rgb4": 1,
    "rgb444": 1,
    "rgb8": 2,
    "rgb888": 2,
    "yuv420": 3,
    "yuv": 3,
}


def parse_snks(snks_path):
    cfg = {
        "format": "rgb565",
        "fps": 30,
        "scale": "fit",
        "source": "",
    }
    with open(snks_path, "r", encoding="utf-8") as f:
        for raw in f:
            line = raw.split("#", 1)[0].strip()
            if not line:
                continue
            if ":" in line:
                k, v = line.split(":", 1)
            elif "=" in line:
                k, v = line.split("=", 1)
            else:
                continue
            k = k.strip().lower()
            v = v.strip()
            if k == "format":
                cfg["format"] = v.lower()
            elif k == "fps":
                cfg["fps"] = max(1, min(60, int(v)))
            elif k in ("scale", "mode", "fit"):
                cfg["scale"] = v.lower()
            elif k in ("source", "input", "file"):
                cfg["source"] = v

    base_dir = os.path.dirname(snks_path)
    stem = os.path.splitext(os.path.basename(snks_path))[0]
    src_path = ""
    if cfg["source"]:
        cand = os.path.join(base_dir, cfg["source"])
        if os.path.exists(cand):
            src_path = cand
    if not src_path:
        for ext in (".mp4", ".mkv", ".mov", ".avi", ".webm", ".wmv"):
            cand = os.path.join(base_dir, stem + ext)
            if os.path.exists(cand):
                src_path = cand
                break
    if not src_path:
        raise FileNotFoundError(f"No source video found for {snks_path}")

    return src_path, cfg["fps"], cfg["format"], cfg["scale"]


def encode_audio_adpcm(ffmpeg_exe, in_path, sample_rate=32000, channels=2):
    cmd = [
        ffmpeg_exe, "-y", "-v", "error",
        "-i", in_path,
        "-vn", "-ar", str(sample_rate), "-ac", str(channels),
        "-f", "s16le", "-"
    ]
    proc = subprocess.Popen(cmd, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    raw_pcm, _ = proc.communicate()
    if proc.returncode != 0 or not raw_pcm:
        return b""

    samples = array.array("h")
    samples.frombytes(raw_pcm[: (len(raw_pcm) // (2 * channels)) * (2 * channels)])
    if len(samples) == 0:
        return b""

    if channels == 1:
        return bytes(encode_channel(samples))

    ch0 = encode_channel(samples[0::2])
    ch1 = encode_channel(samples[1::2])
    n = min(len(ch0), len(ch1))
    interleaved = bytearray(n * 2)
    interleaved[0::2] = ch0[:n]
    interleaved[1::2] = ch1[:n]
    return bytes(interleaved)


def pack_run_pixels(curr_rgb, start_idx, run_len, fmt_id):
    out = bytearray()
    if fmt_id == 0:  # RGB565
        for k in range(run_len):
            p = (start_idx + k) * 3
            v = ((curr_rgb[p] >> 3) << 11) | ((curr_rgb[p + 1] >> 2) << 5) | (curr_rgb[p + 2] >> 3)
            out.append(v & 0xFF)
            out.append((v >> 8) & 0xFF)
    elif fmt_id == 1:  # RGB444 (12-bit packed: 2 pixels -> 3 bytes)
        k = 0
        while k < run_len:
            p0 = (start_idx + k) * 3
            r0 = curr_rgb[p0] >> 4
            g0 = curr_rgb[p0 + 1] >> 4
            b0 = curr_rgb[p0 + 2] >> 4
            if k + 1 < run_len:
                p1 = (start_idx + k + 1) * 3
                r1 = curr_rgb[p1] >> 4
                g1 = curr_rgb[p1 + 1] >> 4
                b1 = curr_rgb[p1 + 2] >> 4
                out.append((r0 << 4) | g0)
                out.append((b0 << 4) | r1)
                out.append((g1 << 4) | b1)
            else:
                out.append((r0 << 4) | g0)
                out.append(b0 << 4)
            k += 2
    else:  # RGB888 (BGR order matching AssetFormats.cpp)
        for k in range(run_len):
            p = (start_idx + k) * 3
            out.append(curr_rgb[p + 2])
            out.append(curr_rgb[p + 1])
            out.append(curr_rgb[p])
    return out


def encode_frame_rle_numpy(curr_rgb, prev_rgb, fmt_id, is_key):
    frame_pix = curr_rgb.shape[0]
    if fmt_id == 0:
        curr_key = (
            ((curr_rgb[:, 0].astype(np.uint16) >> 3) << 11) |
            ((curr_rgb[:, 1].astype(np.uint16) >> 2) << 5) |
            (curr_rgb[:, 2].astype(np.uint16) >> 3)
        )
        curr_bytes = curr_key.astype("<u2", copy=False)
    elif fmt_id == 1:
        q = (curr_rgb >> 4).astype(np.uint16)
        curr_key = (q[:, 0] << 8) | (q[:, 1] << 4) | q[:, 2]
        curr_bytes = None
    else:
        curr_key = (
            (curr_rgb[:, 0].astype(np.uint32) << 16) |
            (curr_rgb[:, 1].astype(np.uint32) << 8) |
            curr_rgb[:, 2].astype(np.uint32)
        )
        curr_bytes = curr_rgb[:, ::-1].astype(np.uint8, copy=False)

    if is_key:
        diff_list = [True] * frame_pix
    else:
        diff_list = (curr_key != prev_rgb).tolist()

    opcodes = bytearray()
    idx = 0
    flat_rgb = curr_rgb.reshape(-1) if fmt_id == 1 else None
    while idx < frame_pix:
        skip = 0
        while idx + skip < frame_pix and skip < 65535 and not diff_list[idx + skip]:
            skip += 1
        if skip > 0:
            opcodes.append(0x01)
            opcodes.extend(struct.pack("<H", skip))
            idx += skip
        if idx >= frame_pix:
            break

        run = 0
        while idx + run < frame_pix and run < 65535:
            if not diff_list[idx + run]:
                look = 1
                while look < 4 and idx + run + look < frame_pix and not diff_list[idx + run + look]:
                    look += 1
                if look >= 4:
                    break
            run += 1
        if run > 0:
            opcodes.append(0x02)
            opcodes.extend(struct.pack("<H", run))
            if fmt_id == 1:
                opcodes.extend(pack_run_pixels(flat_rgb, idx, run, 1))
            else:
                opcodes.extend(curr_bytes[idx: idx + run].tobytes())
            idx += run

    opcodes.append(0x00)
    return bytes(opcodes), curr_key


def encode_yuv420_blocks(buf, prev_yuv, w, h, is_key):
    y_size = w * h
    half_w = w // 2
    half_h = h // 2
    u_size = half_w * half_h
    blocks_x = w // 8
    blocks_y = h // 8
    total_blocks = blocks_x * blocks_y

    if HAS_NUMPY:
        curr = np.frombuffer(buf, dtype=np.uint8)
        curr_y = curr[:y_size].reshape(h, w)
        curr_u = curr[y_size:y_size + u_size].reshape(half_h, half_w)
        curr_v = curr[y_size + u_size:].reshape(half_h, half_w)

        def pack_block(bx, by):
            cx, cy = bx >> 1, by >> 1
            return (
                curr_y[by:by + 8, bx:bx + 8].tobytes() +
                curr_u[cy:cy + 4, cx:cx + 4].tobytes() +
                curr_v[cy:cy + 4, cx:cx + 4].tobytes()
            )

        if is_key or prev_yuv is None:
            opcodes = bytearray()
            opcodes.append(0x02)
            opcodes.extend(struct.pack("<H", total_blocks))
            for by in range(0, h, 8):
                for bx in range(0, w, 8):
                    opcodes.extend(pack_block(bx, by))
            opcodes.append(0x00)
            return bytes(opcodes), curr.copy()

        prev_y = prev_yuv[:y_size].reshape(h, w)
        prev_u = prev_yuv[y_size:y_size + u_size].reshape(half_h, half_w)
        prev_v = prev_yuv[y_size + u_size:].reshape(half_h, half_w)
        recon = prev_yuv.copy()
        recon_y = recon[:y_size].reshape(h, w)
        recon_u = recon[y_size:y_size + u_size].reshape(half_h, half_w)
        recon_v = recon[y_size + u_size:].reshape(half_h, half_w)

        mv_candidates = (
            (-2, 0), (2, 0), (0, -2), (0, 2),
            (-4, 0), (4, 0), (0, -4), (0, 4),
            (-8, 0), (8, 0), (0, -8), (0, 8),
            (-4, -4), (4, 4), (-4, 4), (4, -4),
        )

        decisions = []
        for by in range(0, h, 8):
            for bx in range(0, w, 8):
                cy_blk = curr_y[by:by + 8, bx:bx + 8].astype(np.int16)
                zero_sad = int(np.abs(cy_blk - prev_y[by:by + 8, bx:bx + 8]).sum())
                if zero_sad <= 320:
                    decisions.append((1, 0, 0, bx, by))
                    continue

                best_sad = zero_sad
                best_dx, best_dy = 0, 0
                for dx, dy in mv_candidates:
                    sx = max(0, min(w - 8, bx + dx))
                    sy = max(0, min(h - 8, by + dy))
                    sad = int(np.abs(cy_blk - prev_y[sy:sy + 8, sx:sx + 8]).sum())
                    if sad < best_sad:
                        best_sad = sad
                        best_dx, best_dy = dx, dy
                        if best_sad <= 160:
                            break

                if best_dx != 0 or best_dy != 0:
                    if best_sad <= 400 and best_sad * 10 <= zero_sad * 8:
                        sx = max(0, min(w - 8, bx + best_dx))
                        sy = max(0, min(h - 8, by + best_dy))
                        cx, cy = bx >> 1, by >> 1
                        scx, scy = sx >> 1, sy >> 1
                        recon_y[by:by + 8, bx:bx + 8] = prev_y[sy:sy + 8, sx:sx + 8]
                        recon_u[cy:cy + 4, cx:cx + 4] = prev_u[scy:scy + 4, scx:scx + 4]
                        recon_v[cy:cy + 4, cx:cx + 4] = prev_v[scy:scy + 4, scx:scx + 4]
                        decisions.append((3, best_dx, best_dy, bx, by))
                        continue

                cx, cy = bx >> 1, by >> 1
                recon_y[by:by + 8, bx:bx + 8] = curr_y[by:by + 8, bx:bx + 8]
                recon_u[cy:cy + 4, cx:cx + 4] = curr_u[cy:cy + 4, cx:cx + 4]
                recon_v[cy:cy + 4, cx:cx + 4] = curr_v[cy:cy + 4, cx:cx + 4]
                decisions.append((2, 0, 0, bx, by))

        opcodes = bytearray()
        i = 0
        n_dec = len(decisions)
        while i < n_dec:
            kind, dx, dy, bx, by = decisions[i]
            if kind == 1:
                cnt = 0
                while i + cnt < n_dec and cnt < 65535 and decisions[i + cnt][0] == 1:
                    cnt += 1
                opcodes.append(0x01)
                opcodes.extend(struct.pack("<H", cnt))
                i += cnt
            elif kind == 3:
                cnt = 0
                while i + cnt < n_dec and cnt < 255 and decisions[i + cnt][:3] == (3, dx, dy):
                    cnt += 1
                opcodes.append(0x03)
                opcodes.extend(struct.pack("<Bbb", cnt, dx, dy))
                i += cnt
            else:
                cnt = 0
                while i + cnt < n_dec and cnt < 65535 and decisions[i + cnt][0] == 2:
                    cnt += 1
                opcodes.append(0x02)
                opcodes.extend(struct.pack("<H", cnt))
                for k in range(cnt):
                    _, _, _, rbx, rby = decisions[i + k]
                    opcodes.extend(pack_block(rbx, rby))
                i += cnt
        opcodes.append(0x00)
        return bytes(opcodes), recon

    # Pure Python fallback: raw 8x8 blocks on keyframes/frames
    opcodes = bytearray()
    opcodes.append(0x02)
    opcodes.extend(struct.pack("<H", total_blocks))
    for by in range(0, h, 8):
        for bx in range(0, w, 8):
            for r in range(8):
                off = (by + r) * w + bx
                opcodes.extend(buf[off:off + 8])
            cx, cy = bx >> 1, by >> 1
            for r in range(4):
                off = y_size + (cy + r) * half_w + cx
                opcodes.extend(buf[off:off + 4])
            for r in range(4):
                off = y_size + u_size + (cy + r) * half_w + cx
                opcodes.extend(buf[off:off + 4])
    opcodes.append(0x00)
    return bytes(opcodes), bytearray(buf)


def encode_yuv420_rle_numpy(curr_u8, prev_u8, is_key):
    n = curr_u8.shape[0]
    diff_list = [True] * n if is_key else (curr_u8 != prev_u8).tolist()
    opcodes = bytearray()
    idx = 0
    while idx < n:
        skip = 0
        while idx + skip < n and skip < 65535 and not diff_list[idx + skip]:
            skip += 1
        if skip > 0:
            opcodes.append(0x01)
            opcodes.extend(struct.pack("<H", skip))
            idx += skip
        if idx >= n:
            break
        run = 0
        while idx + run < n and run < 65535:
            if not diff_list[idx + run]:
                look = 1
                while look < 4 and idx + run + look < n and not diff_list[idx + run + look]:
                    look += 1
                if look >= 4:
                    break
            run += 1
        if run > 0:
            opcodes.append(0x02)
            opcodes.extend(struct.pack("<H", run))
            opcodes.extend(curr_u8[idx: idx + run].tobytes())
            idx += run
    opcodes.append(0x00)
    return bytes(opcodes), curr_u8.copy()


def encode_yuv420_rle_pure(curr_b, prev_b, is_key):
    n = len(curr_b)
    opcodes = bytearray()
    idx = 0
    while idx < n:
        if not is_key:
            skip = 0
            while idx + skip < n and skip < 65535 and curr_b[idx + skip] == prev_b[idx + skip]:
                skip += 1
            if skip > 0:
                opcodes.append(0x01)
                opcodes.extend(struct.pack("<H", skip))
                idx += skip
            if idx >= n:
                break
        run = 0
        while idx + run < n and run < 65535:
            if not is_key and curr_b[idx + run] == prev_b[idx + run]:
                look = 1
                while look < 4 and idx + run + look < n and curr_b[idx + run + look] == prev_b[idx + run + look]:
                    look += 1
                if look >= 4:
                    break
            run += 1
        if run > 0:
            opcodes.append(0x02)
            opcodes.extend(struct.pack("<H", run))
            opcodes.extend(curr_b[idx: idx + run])
            idx += run
    opcodes.append(0x00)
    return bytes(opcodes)


def quantize_rgb_pure(raw_frame, fmt_id):
    out = bytearray(raw_frame)
    if fmt_id == 0:
        for i in range(0, len(out), 3):
            out[i] &= 0xF8
            out[i + 1] &= 0xFC
            out[i + 2] &= 0xF8
    elif fmt_id == 1:
        for i in range(len(out)):
            out[i] &= 0xF0
    return out


def encode_frame_rle_pure(curr_q, prev_q, fmt_id, is_key):
    frame_pix = len(curr_q) // 3
    opcodes = bytearray()
    idx = 0
    while idx < frame_pix:
        if not is_key:
            skip = 0
            while idx + skip < frame_pix and skip < 65535:
                p = (idx + skip) * 3
                if curr_q[p] == prev_q[p] and curr_q[p + 1] == prev_q[p + 1] and curr_q[p + 2] == prev_q[p + 2]:
                    skip += 1
                else:
                    break
            if skip > 0:
                opcodes.append(0x01)
                opcodes.extend(struct.pack("<H", skip))
                idx += skip
            if idx >= frame_pix:
                break

        run = 0
        while idx + run < frame_pix and run < 65535:
            if not is_key:
                p = (idx + run) * 3
                if curr_q[p] == prev_q[p] and curr_q[p + 1] == prev_q[p + 1] and curr_q[p + 2] == prev_q[p + 2]:
                    look = 1
                    while look < 4 and idx + run + look < frame_pix:
                        p2 = (idx + run + look) * 3
                        if curr_q[p2] == prev_q[p2] and curr_q[p2 + 1] == prev_q[p2 + 1] and curr_q[p2 + 2] == prev_q[p2 + 2]:
                            look += 1
                        else:
                            break
                    if look >= 4:
                        break
            run += 1
        if run > 0:
            opcodes.append(0x02)
            opcodes.extend(struct.pack("<H", run))
            opcodes.extend(pack_run_pixels(curr_q, idx, run, fmt_id))
            idx += run

    opcodes.append(0x00)
    return bytes(opcodes)


def build_scale_filter(fps, target_w, target_h, scale_mode):
    m = scale_mode.lower()
    if m == "crop":
        return (
            f"fps={fps},scale={target_w}:{target_h}:force_original_aspect_ratio=increase,"
            f"crop={target_w}:{target_h}"
        )
    if m == "stretch":
        return f"fps={fps},scale={target_w}:{target_h},setsar=1"
    # default: fit (letterbox with black bars)
    return (
        f"fps={fps},scale={target_w}:{target_h}:force_original_aspect_ratio=decrease,"
        f"pad={target_w}:{target_h}:(ow-iw)/2:(oh-ih)/2"
    )


def convert_video_to_snaky(in_path, out_path, fps=30, fmt_name="rgb565", scale_mode="fit",
                           target_w=400, target_h=240, audio_rate=32000, channels=2):
    if fmt_name not in FORMAT_MAP:
        raise ValueError(f"Unsupported format '{fmt_name}' (expected rgb565, rgb4, rgb8, or yuv420)")
    fmt_id = FORMAT_MAP[fmt_name]
    if fmt_id == 3:
        target_w = max(8, (target_w // 8) * 8)
        target_h = max(8, (target_h // 8) * 8)

    ffmpeg_exe = find_ffmpeg()
    out_dir = os.path.dirname(os.path.abspath(out_path))
    if out_dir:
        os.makedirs(out_dir, exist_ok=True)

    audio_data = encode_audio_adpcm(ffmpeg_exe, in_path, sample_rate=audio_rate, channels=channels)
    has_audio = len(audio_data) > 0

    vf = build_scale_filter(fps, target_w, target_h, scale_mode)
    pix_fmt = "yuvj420p" if fmt_id == 3 else "rgb24"
    cmd_vid = [
        ffmpeg_exe, "-y", "-v", "error",
        "-i", in_path,
        "-vf", vf,
        "-pix_fmt", pix_fmt,
        "-f", "rawvideo", "-"
    ]

    frame_pix = target_w * target_h
    raw_frame_bytes = (frame_pix * 3) // 2 if fmt_id == 3 else frame_pix * 3

    proc = subprocess.Popen(cmd_vid, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    tmp_out = out_path + ".tmp"
    total_frames = 0
    audio_offset = 0
    align_bytes = 2 if channels == 2 else 1
    bytes_per_sec = float(audio_rate * channels) / 2.0

    try:
        with open(tmp_out, "wb") as of:
            header = struct.pack(
                "<4sHHHBBIHBBIII",
                b"SNKY", 0x0100, target_w, target_h, fps, fmt_id,
                0, audio_rate, channels, 2 if has_audio else 0, 0, 0, 0
            )
            of.write(header)

            prev_state = None

            while True:
                buf = proc.stdout.read(raw_frame_bytes)
                if not buf or len(buf) < raw_frame_bytes:
                    break

                fi = total_frames
                if has_audio:
                    ideal_end = int(round((fi + 1) * bytes_per_sec / float(fps)))
                    ideal_end = (ideal_end // align_bytes) * align_bytes
                    ideal_end = min(ideal_end, len(audio_data))
                    if ideal_end > audio_offset:
                        csize = ideal_end - audio_offset
                        of.write(struct.pack("<I", 0x03 | ((csize & 0xFFFFFF) << 8)))
                        of.write(audio_data[audio_offset:ideal_end])
                        audio_offset = ideal_end

                is_key = (fi == 0 or (fi % 30) == 0)
                if fmt_id == 3:
                    if HAS_NUMPY:
                        yuv = np.frombuffer(buf, dtype=np.uint8)
                        if prev_state is None or is_key:
                            prev_state = np.zeros(raw_frame_bytes, dtype=np.uint8)
                        if not is_key:
                            diff = np.abs(yuv.astype(np.int16) - prev_state.astype(np.int16))
                            yuv = np.where(diff <= 3, prev_state, yuv)
                        opcodes, prev_state = encode_yuv420_rle_numpy(yuv, prev_state, is_key)
                    else:
                        if prev_state is None:
                            prev_state = bytearray(raw_frame_bytes)
                        opcodes = encode_yuv420_rle_pure(buf, prev_state, is_key)
                        prev_state = bytearray(buf)
                elif HAS_NUMPY:
                    rgb = np.frombuffer(buf, dtype=np.uint8).reshape(frame_pix, 3)
                    if prev_state is None:
                        prev_state = np.zeros(frame_pix, dtype=np.uint32 if fmt_id == 2 else np.uint16)
                    opcodes, prev_state = encode_frame_rle_numpy(rgb, prev_state, fmt_id, is_key)
                else:
                    curr_q = quantize_rgb_pure(buf, fmt_id)
                    if prev_state is None:
                        prev_state = bytearray(raw_frame_bytes)
                    opcodes = encode_frame_rle_pure(curr_q, prev_state, fmt_id, is_key)
                    prev_state = curr_q

                ctype = 0x01 if is_key else 0x02
                of.write(struct.pack("<I", ctype | ((len(opcodes) & 0xFFFFFF) << 8)))
                of.write(opcodes)
                total_frames += 1

            err_bytes = proc.stderr.read()
            ret = proc.wait()
            if ret != 0 or total_frames == 0:
                raise RuntimeError(
                    f"FFmpeg video conversion failed for {in_path}: {err_bytes.decode('utf-8', errors='ignore')}"
                )

            of.seek(12)
            of.write(struct.pack("<I", total_frames))

        os.replace(tmp_out, out_path)
    except Exception:
        if os.path.exists(tmp_out):
            try:
                os.remove(tmp_out)
            except Exception:
                pass
        raise


if __name__ == "__main__":
    if len(sys.argv) < 3:
        print("Usage: python vid2snaky.py <input.snks|mp4|mkv> <output.snaky> [fps=30] [format=rgb565] [scale=fit]")
        sys.exit(1)
    in_arg = sys.argv[1]
    out_arg = sys.argv[2]
    if in_arg.lower().endswith(".snks"):
        src, target_fps, fmt_name, scale_mode = parse_snks(in_arg)
        convert_video_to_snaky(src, out_arg, fps=target_fps, fmt_name=fmt_name, scale_mode=scale_mode)
    else:
        target_fps = int(sys.argv[3]) if len(sys.argv) >= 4 else 30
        fmt_name = sys.argv[4].lower() if len(sys.argv) >= 5 else "rgb565"
        scale_mode = sys.argv[5].lower() if len(sys.argv) >= 6 else "fit"
        convert_video_to_snaky(in_arg, out_arg, fps=target_fps, fmt_name=fmt_name, scale_mode=scale_mode)

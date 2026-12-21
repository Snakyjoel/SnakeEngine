import os
import sys
import struct
import subprocess
import wave
import io
import array
import shutil
import urllib.request
import zipfile
import tempfile

IMA_INDEX_TABLE = (-1, -1, -1, -1, 2, 4, 6, 8)
IMA_STEP_TABLE = (
    7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31, 34, 37, 41, 45, 
    50, 55, 60, 66, 73, 80, 88, 97, 107, 118, 130, 143, 157, 173, 190, 209, 230, 
    253, 279, 307, 337, 371, 408, 449, 494, 544, 598, 658, 724, 796, 876, 963, 
    1060, 1166, 1282, 1411, 1552, 1707, 1878, 2066, 2272, 2499, 2749, 3024, 3327, 
    3660, 4026, 4428, 4871, 5358, 5894, 6484, 7132, 7845, 8630, 9493, 10442, 11487, 
    12635, 13899, 15289, 16818, 18500, 20350, 22385, 24623, 27086, 29794, 32767
)

FFMPEG_ESSENTIALS_URL = "https://www.gyan.dev/ffmpeg/builds/ffmpeg-release-essentials.zip"

def ensure_ffmpeg(interactive=True):
    script_dir = os.path.dirname(os.path.abspath(__file__))
    root_dir = os.path.abspath(os.path.join(script_dir, ".."))
    root_ffmpeg = os.path.join(root_dir, "ffmpeg.exe")
    if os.path.exists(root_ffmpeg):
        return root_ffmpeg
    sys_ffmpeg = shutil.which("ffmpeg")
    if sys_ffmpeg:
        return sys_ffmpeg

    if not interactive:
        return None

    print("")
    print("[!] ffmpeg.exe was not found in the SnakeEngine root directory.")
    print("    It is required to convert audio (.adp) and video (.snks) assets.")
    try:
        ans = input("    Download ffmpeg.exe automatically and continue? [Y/n]: ").strip().lower()
    except EOFError:
        ans = "n"

    if ans not in ("", "y", "yes", "s", "si"):
        print("Aborted, start diggin in your butt twin. Place ffmpeg.exe in the SnakeEngine root directory and retry.")
        sys.exit(1)

    tmp_zip = os.path.join(tempfile.gettempdir(), "snakeengine_ffmpeg_tmp.zip")
    try:
        print(f"Downloading FFmpeg from {FFMPEG_ESSENTIALS_URL} ...")
        def _reporthook(block_num, block_size, total_size):
            if total_size > 0:
                pct = min(100, int(block_num * block_size * 100 / total_size))
                sys.stdout.write(f"\r    Progress: {pct}%")
                sys.stdout.flush()

        urllib.request.urlretrieve(FFMPEG_ESSENTIALS_URL, tmp_zip, _reporthook)
        print("\n    Extracting ffmpeg.exe...")
        extracted = False
        with zipfile.ZipFile(tmp_zip, "r") as zf:
            for member in zf.namelist():
                if member.lower().endswith("/bin/ffmpeg.exe") or member.lower() == "ffmpeg.exe":
                    with zf.open(member) as src, open(root_ffmpeg, "wb") as dst:
                        shutil.copyfileobj(src, dst)
                    extracted = True
                    break
        if not extracted or not os.path.exists(root_ffmpeg):
            raise RuntimeError("bin/ffmpeg.exe not found inside downloaded archive.")
        print(f"    Saved to {root_ffmpeg}. Retrying build...\n")
        return root_ffmpeg
    except Exception as exc:
        print(f"\n[ERROR] Failed to download ffmpeg.exe: {exc}")
        sys.exit(1)
    finally:
        if os.path.exists(tmp_zip):
            try:
                os.remove(tmp_zip)
            except OSError:
                pass

def find_ffmpeg():
    script_dir = os.path.dirname(os.path.abspath(__file__))
    root_ffmpeg = os.path.abspath(os.path.join(script_dir, "..", "ffmpeg.exe"))
    if os.path.exists(root_ffmpeg):
        return root_ffmpeg
    sys_ffmpeg = shutil.which("ffmpeg")
    if sys_ffmpeg:
        return sys_ffmpeg
    return ensure_ffmpeg(interactive=True)

def decode_audio_to_pcm(in_path, target_sr, channels=None):
    ffmpeg = find_ffmpeg()
    cmd = [
        ffmpeg, '-y', '-v', 'error',
        '-i', in_path,
    ]
    if target_sr and int(target_sr) > 0:
        cmd.extend(['-ar', str(target_sr)])
    if channels:
        cmd.extend(['-ac', str(channels)])
    cmd.extend(['-acodec', 'pcm_s16le', '-f', 'wav', '-'])

    proc = subprocess.Popen(cmd, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    wav_bytes, err = proc.communicate()
    if proc.returncode != 0:
        raise RuntimeError(f"FFmpeg decode error: {err.decode('utf-8', errors='ignore')}")
    return wav_bytes

def encode_channel(samples):
    pred = 0
    step_idx = 0
    step_tbl = IMA_STEP_TABLE
    idx_tbl = IMA_INDEX_TABLE
    out_bytes = bytearray((len(samples) + 1) // 2)
    b_idx = 0
    has_low = False
    low_nibble = 0

    for s in samples:
        diff = s - pred
        sign = 8 if diff < 0 else 0
        if sign:
            diff = -diff

        step = step_tbl[step_idx]
        delta = 0
        vpdiff = step >> 3

        if diff >= step:
            delta |= 4
            diff -= step
            vpdiff += step
        step >>= 1
        if diff >= step:
            delta |= 2
            diff -= step
            vpdiff += step
        step >>= 1
        if diff >= step:
            delta |= 1
            vpdiff += step

        if sign:
            pred -= vpdiff
        else:
            pred += vpdiff
        if pred > 32767:
            pred = 32767
        elif pred < -32768:
            pred = -32768

        step_idx += idx_tbl[delta]
        if step_idx < 0:
            step_idx = 0
        elif step_idx > 88:
            step_idx = 88

        nibble = sign | delta
        if not has_low:
            low_nibble = nibble
            has_low = True
        else:
            out_bytes[b_idx] = low_nibble | (nibble << 4)
            b_idx += 1
            has_low = False

    if has_low:
        out_bytes[b_idx] = low_nibble
        b_idx += 1

    return out_bytes[:b_idx]

def convert_ogg_to_adp(in_path, out_path, target_sr=44100, target_channels=None):
    wav_bytes = decode_audio_to_pcm(in_path, target_sr, target_channels)
    
    with wave.open(io.BytesIO(wav_bytes), 'rb') as wf:
        channels = wf.getnchannels()

    if channels > 2:
        wav_bytes = decode_audio_to_pcm(in_path, target_sr, channels=2)
        with wave.open(io.BytesIO(wav_bytes), 'rb') as wf:
            channels = wf.getnchannels()
            actual_sr = wf.getframerate()
            sampwidth = wf.getsampwidth()
            num_frames = wf.getnframes()
            raw_pcm = wf.readframes(num_frames)
    else:
        with wave.open(io.BytesIO(wav_bytes), 'rb') as wf:
            actual_sr = wf.getframerate()
            sampwidth = wf.getsampwidth()
            num_frames = wf.getnframes()
            raw_pcm = wf.readframes(num_frames)

    if sampwidth != 2:
        raise RuntimeError(f"Expected 16-bit PCM (sampwidth=2), got sampwidth={sampwidth}")
    if channels not in (1, 2):
        raise RuntimeError(f"Unsupported channel count: {channels}")

    samples = array.array('h')
    samples.frombytes(raw_pcm)
    if sys.byteorder == 'big':
        samples.byteswap()

    if channels == 1:
        # pad to even sample count so adpcm nibbles fill complete bytes
        if len(samples) % 2 != 0:
            samples.append(samples[-1] if len(samples) > 0 else 0)
        num_samples = len(samples)
        raw_adp = encode_channel(samples)
    else:
        if len(samples) % 2 != 0:
            samples = samples[:-1]
        left_samples = samples[0::2]
        right_samples = samples[1::2]
        if len(left_samples) % 2 != 0:
            left_samples.append(left_samples[-1] if len(left_samples) > 0 else 0)
            right_samples.append(right_samples[-1] if len(right_samples) > 0 else 0)
        num_samples = len(left_samples)
        encoded_l = encode_channel(left_samples)
        encoded_r = encode_channel(right_samples)

        total_len = len(encoded_l)
        raw_adp = bytearray(total_len * 2)
        raw_adp[0::2] = encoded_l
        raw_adp[1::2] = encoded_r

    header = struct.pack('<4sIIB7s', b'SADP', int(actual_sr), int(num_samples), int(channels), b'\x00' * 7)

    os.makedirs(os.path.dirname(os.path.abspath(out_path)), exist_ok=True)
    tmp_path = f"{out_path}.tmp.{os.getpid()}"
    try:
        with open(tmp_path, 'wb') as f:
            f.write(header)
            f.write(raw_adp)
        os.replace(tmp_path, out_path)
    finally:
        if os.path.exists(tmp_path):
            try:
                os.remove(tmp_path)
            except OSError:
                pass

if __name__ == '__main__':
    if len(sys.argv) >= 2 and sys.argv[1] == '--ensure-ffmpeg':
        ensure_ffmpeg(interactive=True)
        sys.exit(0)
    if len(sys.argv) < 3:
        print("Usage: python ogg2adp.py <input.ogg|input.adps> <output.adp> [sample_rate]")
        sys.exit(1)
    in_file = sys.argv[1]
    out_file = sys.argv[2]
    sr = int(sys.argv[3]) if len(sys.argv) > 3 else 44100
    ch = None
    if in_file.lower().endswith('.adps'):
        base = os.path.splitext(in_file)[0]
        for ext in ('.ogg', '.wav'):
            cand = base + ext
            if os.path.exists(cand):
                audio_file = cand
                break
        else:
            print(f"Error: companion audio not found for {in_file}")
            sys.exit(1)
        with open(in_file, 'r', encoding='utf-8', errors='ignore') as f:
            for line in f:
                line = line.split('#', 1)[0].strip()
                if ':' in line:
                    k, v = [p.strip().lower() for p in line.split(':', 1)]
                    if k == 'rate' and v.isdigit():
                        sr = int(v)
                    elif k == 'channels' and v.isdigit():
                        ch = int(v)
        in_file = audio_file
    convert_ogg_to_adp(in_file, out_file, sr, ch)

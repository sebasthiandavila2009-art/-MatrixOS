#!/usr/bin/env python3
"""
Builds assets/sounds.bin from assets/sounds/*.wav: MatrixOS's system sounds,
as 16-bit mono at 22050 Hz (what the sound driver plays).

  MXSN  u32 count
  then per sound: char name[24], u32 offset (bytes from the start), u32 samples
  then the samples (signed 16-bit, little-endian)

Uses ffmpeg to convert if it's installed (any format), otherwise Python's
wave module (WAV only).
"""
import glob, os, struct, subprocess, sys, wave, array

RATE = 22050

def load(path):
    try:
        raw = subprocess.run(['ffmpeg', '-v', 'error', '-i', path, '-ac', '1', '-ar', str(RATE),
                              '-f', 's16le', '-'], capture_output=True, check=True).stdout
        return array.array('h', raw)
    except (OSError, subprocess.CalledProcessError):
        w = wave.open(path)
        if w.getsampwidth() != 2:
            sys.exit(path + ': use 16-bit WAV files (or install ffmpeg)')
        data = array.array('h', w.readframes(w.getnframes()))
        ch, rate = w.getnchannels(), w.getframerate()
        mono = array.array('h', (sum(data[i:i + ch]) // ch for i in range(0, len(data), ch)))
        step = rate / RATE
        return array.array('h', (mono[int(i * step)] for i in range(int(len(mono) / step))))

sounds = []
for path in sorted(glob.glob(os.path.join('assets', 'sounds', '*'))):
    name = os.path.splitext(os.path.basename(path))[0][:23]
    sounds.append((name, load(path)))

header = 8 + 32 * len(sounds)
table, blob, offset = b'', b'', header
for name, samples in sounds:
    data = samples.tobytes()
    table += name.encode().ljust(24, b'\0') + struct.pack('<II', offset, len(samples))
    blob += data
    offset += len(data)

out = b'MXSN' + struct.pack('<I', len(sounds)) + table + blob
open(sys.argv[1] if len(sys.argv) > 1 else 'assets/sounds.bin', 'wb').write(out)
print('%d sounds, %d KB' % (len(sounds), len(out) // 1024))

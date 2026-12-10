#!/usr/bin/env python3
"""AUDIO loopback check from macOS: a tone to ESP-Mosaico's speaker, recorded by
its microphone, then level, pitch and glitches of the recording.

Playback and recording go through tools/macaudio.swift (CoreAudio AudioQueue,
built on first use); ffmpeg's avfoundation capture drops and stretches audio
even from the Mac's own speaker. The Mac's default devices are left alone.

  tools/audio_loop.py [--seconds 6] [--freq 1000] [--amp 0.0625] [--wav out.wav]
                      [--input NAME] [--output NAME]

Pass: the tone stands well above the noise floor, its pitch matches (a
recording that runs fast or slow means samples were lost or repeated), and no
millisecond of the tone falls below half the median level or strays more than
5 % in instantaneous frequency (clicks, gaps, skipped or repeated samples).
"""
import argparse
import os
import subprocess
import sys
import tempfile
import wave

import numpy as np

RATE = 48000
HERE = os.path.dirname(os.path.abspath(__file__))
HELPER = os.path.expanduser("~/.cache/port/macaudio")
CHUNK_S = 2


def helper():
    src = os.path.join(HERE, "macaudio.swift")
    if not os.path.exists(HELPER) or os.path.getmtime(HELPER) < os.path.getmtime(src):
        os.makedirs(os.path.dirname(HELPER), exist_ok=True)
        subprocess.run(["swiftc", "-O", src, "-o", HELPER], check=True)
    return HELPER


def analyse(path, freq):
    with wave.open(path) as w:
        if w.getsampwidth() != 2 or w.getframerate() != RATE:
            return {"ok": False, "why": f"unexpected wav format: {w.getsampwidth() * 8}-bit @ {w.getframerate()} Hz"}
        x = np.frombuffer(w.readframes(w.getnframes()), np.int16).astype(float)
        channels = w.getnchannels()
    if channels > 1:
        x = x.reshape(-1, channels)[:, 0]
    # the recording starts before the tone: find where it is loud
    win = RATE // 100
    if len(x) < win:
        return {"ok": False, "why": "recording too short"}
    env = np.sqrt((x[: len(x) // win * win].reshape(-1, win) ** 2).mean(1))
    on = np.where(env > 0.5 * np.percentile(env, 95))[0]
    if len(on) < 50:
        return {"ok": False, "why": "tone not found in the recording"}
    seg = x[(on[0] + 20) * win : (on[-1] - 20) * win]
    ms = RATE // 1000
    if len(seg) < ms * 2:
        return {"ok": False, "why": "tone segment too short"}

    spec = np.abs(np.fft.rfft(seg * np.hanning(len(seg))))
    fr = np.fft.rfftfreq(len(seg), 1 / RATE)
    above = fr > 100
    if not above.any():
        return {"ok": False, "why": "insufficient frequency resolution"}
    peak = fr[np.argmax(spec[above]) + np.argmax(above)]
    band = (fr > freq - 20) & (fr < freq + 20)
    floor_mask = (fr > 200) & (fr < 8000)
    if not band.any() or not floor_mask.any():
        return {"ok": False, "why": "frequency band out of range"}
    floor = max(float(np.median(spec[floor_mask])), 1e-12)
    snr = 20 * np.log10(max(float(spec[band].max()), 1e-12) / floor)

    # per millisecond: level and instantaneous frequency of the band around the tone
    # (chunks overlap by PAD so the filter's wrap-around at chunk edges is dropped)
    pad = 50 * ms
    amps, freqs = [], []
    n = CHUNK_S * RATE
    for i in range(0, len(seg) - ms, n):
        lo = max(0, i - pad)
        c = seg[lo : i + n + pad]
        F = np.fft.fft(c)
        f = np.fft.fftfreq(len(c), 1 / RATE)
        F[(f < freq * 0.7) | (f > freq * 1.3)] = 0
        z = np.fft.ifft(F)
        z = z[i - lo : i - lo + min(n, len(seg) - i) + 1]
        k = (len(z) - 1) // ms * ms
        if k <= 0:
            continue
        inst = np.diff(np.unwrap(np.angle(z)))[:k] * RATE / (2 * np.pi)
        amps.append(np.abs(z)[:k].reshape(-1, ms).mean(1))
        freqs.append(inst.reshape(-1, ms).mean(1))
    if not amps:
        return {"ok": False, "why": "tone segment too short for per-ms analysis"}
    a, f = np.concatenate(amps), np.concatenate(freqs)
    bad = (a < 0.5 * np.median(a)) | (np.abs(f - freq) > 0.05 * freq)
    idx = np.where(bad)[0]
    glitches = len(np.split(idx, np.where(np.diff(idx) > 1)[0] + 1)) if len(idx) else 0

    level = 20 * np.log10(np.sqrt((seg**2).mean()) / 32768 + 1e-12)
    pitch_err = (peak - freq) / freq * 100
    ok = bool(snr > 30 and abs(pitch_err) < 0.2 and glitches == 0)
    return {"ok": ok, "seconds": round(len(seg) / RATE, 2), "level_dbfs": round(level, 1),
            "tone_over_floor_db": round(snr, 1), "pitch_hz": round(float(peak), 2),
            "pitch_error_pct": round(float(pitch_err), 3), "glitches": glitches, "glitch_ms": int(len(idx)),
            "first_glitch_s": round(float(idx[0]) / 1000 + 0.2, 3) if len(idx) else None,
            "freq_jitter_hz": round(float(np.std(f[~bad])) if (~bad).any() else 0, 2)}


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--seconds", type=float, default=6)
    ap.add_argument("--freq", type=float, default=1000)
    ap.add_argument("--amp", type=float, default=0.0625, help="tone amplitude, fraction of full scale")
    ap.add_argument("--warmup", type=float, default=0.5, help="silence before the tone while AudioQueue settles")
    ap.add_argument("--wav")
    ap.add_argument("--input", default="ESP-Mosaico Audio",
                    help="input name (default: ESP-Mosaico Audio; PORT Audio for older firmware)")
    ap.add_argument("--output", default="ESP-Mosaico Audio",
                    help="output name (default: ESP-Mosaico Audio; PORT Audio for older firmware)")
    a = ap.parse_args()
    if a.wav:
        wav = a.wav
    else:
        fd, wav = tempfile.mkstemp(suffix=".wav")
        os.close(fd)
    subprocess.run([helper(), "run", "--play", a.output, "--rec", a.input, "--seconds", str(a.seconds + 1.5 + a.warmup),
                    "--lead", "0.5", "--warmup", str(a.warmup), "--freq", str(a.freq), "--amp", str(a.amp), "--wav", wav], check=True)
    r = analyse(wav, a.freq)
    print(r)
    print(f"recording: {wav}")
    return 0 if r["ok"] else 1


if __name__ == "__main__":
    sys.exit(main())

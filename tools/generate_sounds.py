#!/usr/bin/env python3
"""
Procedural WAV sound synthesizer for Nations Revenge.

Generates 15 mono 16-bit PCM 22050 Hz .wav files in Data/Sounds/ using only the
Python standard library (math, random, struct, wave, os).

Run from repo root:
    python3 tools/generate_sounds.py
"""

import math
import os
import random
import struct
import wave

SAMPLE_RATE = 22050
TWO_PI = 2.0 * math.pi


def clamp(x, lo=-1.0, hi=1.0):
    return lo if x < lo else (hi if x > hi else x)


def soft_limit(samples, peak_target=0.88):
    if not samples:
        return samples
    # Soft tanh saturation followed by peak normalization to prevent clipping.
    shaped = [math.tanh(s * 1.15) for s in samples]
    max_amp = max(abs(s) for s in shaped)
    if max_amp > 1e-6:
        scale = peak_target / max_amp
        shaped = [s * scale for s in shaped]
    return shaped


def make_loop(samples, fade_samples=1100):
    """Equal-power / linear overlap crossfade so start and end match seamlessly."""
    n = len(samples)
    if n <= fade_samples * 2:
        return samples
    out = list(samples)
    for i in range(fade_samples):
        t = i / float(fade_samples)
        # Blend tail into head smoothly
        head = samples[i]
        tail = samples[n - fade_samples + i]
        out[i] = head * t + tail * (1.0 - t)
    return out[: n - fade_samples]


def write_wav(path, samples):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    pcm = bytearray()
    for s in samples:
        val = int(round(clamp(s, -1.0, 1.0) * 32767.0))
        pcm.extend(struct.pack("<h", val))
    with wave.open(path, "wb") as wf:
        wf.setnchannels(1)
        wf.setsampwidth(2)
        wf.setframerate(SAMPLE_RATE)
        wf.writeframes(bytes(pcm))


def lowpass_filter(samples, cutoff_hz):
    rc = 1.0 / (TWO_PI * cutoff_hz)
    dt = 1.0 / SAMPLE_RATE
    alpha = dt / (rc + dt)
    out = [0.0] * len(samples)
    y = 0.0
    for i, x in enumerate(samples):
        y = y + alpha * (x - y)
        out[i] = y
    return out


def highpass_filter(samples, cutoff_hz):
    rc = 1.0 / (TWO_PI * cutoff_hz)
    dt = 1.0 / SAMPLE_RATE
    alpha = rc / (rc + dt)
    out = [0.0] * len(samples)
    y = 0.0
    prev_x = 0.0
    for i, x in enumerate(samples):
        y = alpha * (y + x - prev_x)
        prev_x = x
        out[i] = y
    return out


def synth_jetpack_loop():
    rng = random.Random(101)
    dur = 1.6
    n = int(SAMPLE_RATE * dur) + 1200
    noise = [rng.uniform(-1.0, 1.0) for _ in range(n)]
    roar = lowpass_filter(noise, 520.0)
    hiss = highpass_filter(lowpass_filter(noise, 3200.0), 900.0)
    out = []
    for i in range(n):
        t = i / SAMPLE_RATE
        hum = 0.25 * math.sin(TWO_PI * 108.0 * t) + 0.14 * math.sin(TWO_PI * 216.0 * t)
        flutter = 0.85 + 0.15 * math.sin(TWO_PI * 17.0 * t)
        out.append((roar[i] * 1.15 + hiss[i] * 0.28 + hum) * flutter)
    return soft_limit(make_loop(out, 1200), 0.72)


def synth_ski_glide_loop():
    rng = random.Random(202)
    dur = 1.6
    n = int(SAMPLE_RATE * dur) + 1200
    noise = [rng.uniform(-1.0, 1.0) for _ in range(n)]
    band = highpass_filter(lowpass_filter(noise, 2600.0), 450.0)
    air = highpass_filter(lowpass_filter(noise, 5500.0), 1800.0)
    out = []
    for i in range(n):
        t = i / SAMPLE_RATE
        swish = 0.88 + 0.12 * math.sin(TWO_PI * 3.5 * t)
        out.append((band[i] * 0.9 + air[i] * 0.35) * swish)
    return soft_limit(make_loop(out, 1200), 0.65)


def synth_recall_channel():
    rng = random.Random(303)
    dur = 1.5
    n = int(SAMPLE_RATE * dur) + 1200
    noise = lowpass_filter([rng.uniform(-1.0, 1.0) for _ in range(n)], 1400.0)
    out = []
    for i in range(n):
        t = i / SAMPLE_RATE
        # Seamless integer-cycle harmonics over ~1.5s loop window
        pulse = 0.75 + 0.25 * math.sin(TWO_PI * 4.0 * t)
        tone = (
            0.55 * math.sin(TWO_PI * 220.0 * t)
            + 0.35 * math.sin(TWO_PI * 330.0 * t)
            + 0.25 * math.sin(TWO_PI * 440.0 * t + 0.4 * math.sin(TWO_PI * 6.0 * t))
        )
        out.append((tone + noise[i] * 0.18) * pulse)
    return soft_limit(make_loop(out, 1200), 0.72)


def synth_spinfusor_fire():
    rng = random.Random(404)
    dur = 0.36
    n = int(SAMPLE_RATE * dur)
    noise = highpass_filter(lowpass_filter([rng.uniform(-1.0, 1.0) for _ in range(n)], 3600.0), 500.0)
    out = []
    phase = 0.0
    ring_phase = 0.0
    for i in range(n):
        t = i / SAMPLE_RATE
        env = math.exp(-t * 9.5) * min(1.0, t / 0.004)
        freq = 360.0 * math.exp(-t * 8.0) + 115.0
        phase += TWO_PI * freq / SAMPLE_RATE
        ring_freq = 780.0 - 240.0 * (t / dur)
        ring_phase += TWO_PI * ring_freq / SAMPLE_RATE
        thump = math.sin(phase)
        disc_ring = 0.38 * math.sin(ring_phase) * math.exp(-t * 7.0)
        out.append((thump * 0.85 + disc_ring + noise[i] * 0.45 * math.exp(-t * 14.0)) * env)
    return soft_limit(out, 0.88)


def synth_chaingun_fire():
    rng = random.Random(505)
    dur = 0.075
    n = int(SAMPLE_RATE * dur)
    noise = highpass_filter(lowpass_filter([rng.uniform(-1.0, 1.0) for _ in range(n)], 4800.0), 300.0)
    out = []
    phase = 0.0
    for i in range(n):
        t = i / SAMPLE_RATE
        env = math.exp(-t * 42.0) * min(1.0, t / 0.002)
        freq = 420.0 * math.exp(-t * 35.0) + 130.0
        phase += TWO_PI * freq / SAMPLE_RATE
        out.append((0.65 * math.sin(phase) + 0.85 * noise[i]) * env)
    return soft_limit(out, 0.85)


def synth_grenade_fire():
    rng = random.Random(606)
    dur = 0.22
    n = int(SAMPLE_RATE * dur)
    noise = lowpass_filter([rng.uniform(-1.0, 1.0) for _ in range(n)], 950.0)
    out = []
    phase = 0.0
    for i in range(n):
        t = i / SAMPLE_RATE
        env = math.exp(-t * 13.0) * min(1.0, t / 0.004)
        freq = 210.0 * math.exp(-t * 11.0) + 75.0
        phase += TWO_PI * freq / SAMPLE_RATE
        thoonk = math.sin(phase) + 0.35 * math.sin(phase * 2.0)
        out.append((thoonk * 0.8 + noise[i] * 0.5 * math.exp(-t * 18.0)) * env)
    return soft_limit(out, 0.88)


def synth_laser_fire():
    dur = 0.24
    n = int(SAMPLE_RATE * dur)
    out = []
    phase = 0.0
    sub_phase = 0.0
    for i in range(n):
        t = i / SAMPLE_RATE
        env = math.exp(-t * 12.5) * min(1.0, t / 0.0015)
        freq = 1950.0 * math.exp(-t * 13.0) + 280.0
        phase += TWO_PI * freq / SAMPLE_RATE
        sub_phase += TWO_PI * (freq * 0.5) / SAMPLE_RATE
        zap = math.sin(phase) + 0.35 * math.tanh(2.2 * math.sin(sub_phase))
        out.append(zap * env)
    return soft_limit(out, 0.86)


def synth_explosion():
    rng = random.Random(707)
    dur = 0.88
    n = int(SAMPLE_RATE * dur)
    raw = [rng.uniform(-1.0, 1.0) for _ in range(n)]
    boom_noise = lowpass_filter(raw, 280.0)
    crackle = highpass_filter(lowpass_filter(raw, 2600.0), 400.0)
    out = []
    phase = 0.0
    for i in range(n):
        t = i / SAMPLE_RATE
        attack = min(1.0, t / 0.004)
        sub_env = math.exp(-t * 4.2) * attack
        crack_env = math.exp(-t * 8.5) * attack
        freq = 135.0 * math.exp(-t * 7.5) + 38.0
        phase += TWO_PI * freq / SAMPLE_RATE
        sub = math.sin(phase) * math.exp(-t * 6.0)
        out.append(sub * 0.75 + boom_noise[i] * 1.4 * sub_env + crackle[i] * 0.65 * crack_env)
    return soft_limit(out, 0.90)


def synth_hitmarker():
    dur = 0.055
    n = int(SAMPLE_RATE * dur)
    out = []
    for i in range(n):
        t = i / SAMPLE_RATE
        env = math.exp(-t * 68.0) * min(1.0, t / 0.001)
        sig = 0.7 * math.sin(TWO_PI * 1850.0 * t) + 0.45 * math.sin(TWO_PI * 2750.0 * t)
        out.append(sig * env)
    return soft_limit(out, 0.82)


def synth_turret_fire():
    rng = random.Random(808)
    dur = 0.11
    n = int(SAMPLE_RATE * dur)
    noise = highpass_filter(lowpass_filter([rng.uniform(-1.0, 1.0) for _ in range(n)], 3400.0), 450.0)
    out = []
    phase = 0.0
    for i in range(n):
        t = i / SAMPLE_RATE
        env = math.exp(-t * 28.0) * min(1.0, t / 0.002)
        freq = 640.0 * math.exp(-t * 24.0) + 180.0
        phase += TWO_PI * freq / SAMPLE_RATE
        out.append((0.75 * math.sin(phase) + 0.5 * noise[i]) * env)
    return soft_limit(out, 0.84)


def synth_wave_horn():
    dur = 1.20
    n = int(SAMPLE_RATE * dur)
    out = []
    for i in range(n):
        t = i / SAMPLE_RATE
        env = min(1.0, t / 0.07) * min(1.0, (dur - t) / 0.18)
        # Two-step brassy fifth warning horn
        base = 110.0 if t < 0.45 else 146.83
        brass = (
            0.55 * math.sin(TWO_PI * base * t)
            + 0.35 * math.sin(TWO_PI * base * 2.0 * t)
            + 0.22 * math.sin(TWO_PI * base * 3.0 * t)
            + 0.12 * math.sin(TWO_PI * base * 4.0 * t)
        )
        out.append(brass * env)
    return soft_limit(out, 0.84)


def synth_recall_complete():
    dur = 0.48
    n = int(SAMPLE_RATE * dur)
    out = []
    phase = 0.0
    for i in range(n):
        t = i / SAMPLE_RATE
        env = min(1.0, t / 0.01) * math.exp(-t * 5.2)
        freq = 440.0 + 660.0 * (t / dur)
        phase += TWO_PI * freq / SAMPLE_RATE
        chime = 0.65 * math.sin(phase) + 0.35 * math.sin(TWO_PI * 880.0 * t)
        out.append(chime * env)
    return soft_limit(out, 0.82)


def synth_blueprint_unlock():
    dur = 0.58
    n = int(SAMPLE_RATE * dur)
    notes = [(0.0, 523.25), (0.10, 659.25), (0.20, 783.99), (0.30, 1046.50)]
    out = [0.0] * n
    for start_t, freq in notes:
        start_i = int(start_t * SAMPLE_RATE)
        for i in range(start_i, n):
            lt = (i - start_i) / SAMPLE_RATE
            env = min(1.0, lt / 0.005) * math.exp(-lt * 7.5)
            out[i] += (0.65 * math.sin(TWO_PI * freq * lt) + 0.25 * math.sin(TWO_PI * freq * 2.0 * lt)) * env
    return soft_limit(out, 0.82)


def synth_heal_pulse():
    dur = 0.32
    n = int(SAMPLE_RATE * dur)
    out = []
    for i in range(n):
        t = i / SAMPLE_RATE
        env = min(1.0, t / 0.02) * math.exp(-t * 7.5)
        sig = (
            0.6 * math.sin(TWO_PI * 523.25 * t)
            + 0.4 * math.sin(TWO_PI * 659.25 * t)
            + 0.25 * math.sin(TWO_PI * 783.99 * t)
        )
        out.append(sig * env)
    return soft_limit(out, 0.78)


def synth_launchpad_boost():
    rng = random.Random(909)
    dur = 0.44
    n = int(SAMPLE_RATE * dur)
    raw = [rng.uniform(-1.0, 1.0) for _ in range(n)]
    whoosh = highpass_filter(lowpass_filter(raw, 4200.0), 380.0)
    out = []
    phase = 0.0
    harm_phase = 0.0
    for i in range(n):
        t = i / SAMPLE_RATE
        u = t / dur
        env = min(1.0, t / 0.008) * math.exp(-t * 6.2)
        freq = 165.0 + 720.0 * (u ** 0.72)
        phase += TWO_PI * freq / SAMPLE_RATE
        harm_phase += TWO_PI * (freq * 1.5) / SAMPLE_RATE
        sweep = 0.70 * math.sin(phase) + 0.38 * math.sin(harm_phase)
        punch = 0.45 * math.sin(TWO_PI * 95.0 * t) * math.exp(-t * 24.0)
        air = whoosh[i] * 0.65 * math.exp(-t * 5.0)
        out.append((sweep + air) * env + punch)
    return soft_limit(out, 0.86)


def main():
    script_dir = os.path.dirname(os.path.abspath(__file__))
    repo_dir = os.path.dirname(script_dir)
    out_dir = os.path.join(repo_dir, "Data", "Sounds")

    sounds = {
        "jetpack_loop.wav": synth_jetpack_loop(),
        "ski_glide_loop.wav": synth_ski_glide_loop(),
        "recall_channel.wav": synth_recall_channel(),
        "spinfusor_fire.wav": synth_spinfusor_fire(),
        "chaingun_fire.wav": synth_chaingun_fire(),
        "grenade_fire.wav": synth_grenade_fire(),
        "laser_fire.wav": synth_laser_fire(),
        "explosion.wav": synth_explosion(),
        "hitmarker.wav": synth_hitmarker(),
        "turret_fire.wav": synth_turret_fire(),
        "wave_horn.wav": synth_wave_horn(),
        "recall_complete.wav": synth_recall_complete(),
        "blueprint_unlock.wav": synth_blueprint_unlock(),
        "heal_pulse.wav": synth_heal_pulse(),
        "launchpad_boost.wav": synth_launchpad_boost(),
    }

    for name, samples in sounds.items():
        path = os.path.join(out_dir, name)
        write_wav(path, samples)
        peak = max((abs(s) for s in samples), default=0.0)
        print(f"wrote {os.path.relpath(path, repo_dir)} ({len(samples)/SAMPLE_RATE:.2f}s, peak={peak:.2f})")


if __name__ == "__main__":
    main()

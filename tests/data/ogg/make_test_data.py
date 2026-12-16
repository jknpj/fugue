#!/usr/bin/env python3
"""Regenerates the Ogg Vorbis test fixtures next to this file (tests/audio_stream_test.cpp). Needs `pip install soundfile numpy`
(libsndfile does the encoding; nothing of it ships).

  tone_short.ogg   1.0 s, 440 Hz, stereo, 44.1 kHz         (short: decoded whole)
  chirp_long.ogg   20 s rising chirp 200 -> 2000 Hz, stereo, 44.1 kHz; the right channel is half as loud  (long: streamed)
  tone_mono_long.ogg  15 s of 330 Hz, mono, 22.05 kHz      (long, mono and a rate that needs resampling)
"""
import os

import numpy as np
import soundfile as sf

here = os.path.dirname(os.path.abspath(__file__))


def write(name, data, rate):
    data = np.asarray(data, dtype=np.float32)  # in 1-second blocks: one big write crashed libsndfile's Vorbis encoder
    channels = 1 if data.ndim == 1 else data.shape[1]
    with sf.SoundFile(os.path.join(here, name), 'w', samplerate=rate, channels=channels, format='OGG', subtype='VORBIS') as f:
        for i in range(0, len(data), rate):
            f.write(data[i:i + rate])
    print(name, os.path.getsize(os.path.join(here, name)))


rate = 44100
t = np.arange(rate) / rate
write('tone_short.ogg', np.stack([0.5 * np.sin(2 * np.pi * 440 * t)] * 2, axis=1), rate)

n = 20 * rate
t = np.arange(n) / rate
phase = 2 * np.pi * (200 * t + (2000 - 200) / (2 * 20) * t * t)
sig = 0.6 * np.sin(phase)
write('chirp_long.ogg', np.stack([sig, 0.5 * sig], axis=1), rate)

r2 = 22050
t = np.arange(15 * r2) / r2
write('tone_mono_long.ogg', 0.5 * np.sin(2 * np.pi * 330 * t), r2)
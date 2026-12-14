"""Synthesize FrameHands' quiet Direct Touch tap cue."""
from math import exp, pi, sin
from struct import pack
import sys
import wave

rate = 24000
with wave.open(sys.argv[1], "wb") as audio:
    audio.setparams((1, 2, rate, 0, "NONE", "not compressed"))
    # Give an idle output a short lead-in so playback keeps the attack of the click.
    audio.writeframesraw(bytes(2 * 720))
    for sample in range(1680):
        t = sample / rate
        envelope = min(1, 1200 * t) * exp(-48 * t) * (1 - sample / 1680)
        tone = 0.76 * sin(2 * pi * 710 * t) + 0.24 * sin(2 * pi * 1370 * t)
        audio.writeframesraw(pack("<h", round(17500 * envelope * tone)))
    audio.writeframesraw(bytes(2 * 480))

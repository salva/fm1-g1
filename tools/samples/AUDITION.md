# BARD / TWANG codec audition

Offline experiment only. Build `libxq.so` as described in `compare_xq.py`
and install the sample generator dependencies plus `visqol-python[accel]==3.8.0`.
From the repository root:

```sh
export OMP_NUM_THREADS=1 OPENBLAS_NUM_THREADS=1
python3 tools/samples/compare_xq.py /path/to/libxq.so build/xq
python3 tools/samples/perceptual_xq.py build/xq
python3 tools/samples/adaptive_xq.py build/xq --library /path/to/libxq.so --threshold 4.1
python3 tools/samples/audition_xq.py build/xq build/listen
```

Open `build/listen/index.html`. A is the shipped μ-law bank and B is the
selected XQ bank. X is redrawn with equal probability after each answer.
Switching notes, codecs or sorting starts a fresh count. To avoid bias,
choose the number of trials in advance, keep the same note and codec,
and leave the scores hidden. Recognizing a difference does not tell you
which version you prefer.

The reference uses the floating-point cuts before μ-law encoding, played
through the same synth. The experiment keeps the original XQ choices
(flat or dynamic shaping per cut, selected by dry preview SNR). All 56
cuts contribute to the byte count; 55 have direct note tests. BASSBOW
is a drone. One velocity and pitch per test cannot cover every playing
condition. The harness predecodes samples, so it cannot estimate device CPU.

The Python ViSQOL Audio port scores mono 48 kHz renders. Each two-second
note is repeated three times after 400 ms of silence to cover attacks in
the analysis windows. Identical audio scores about 4.73 with this model.
`mos` compares to the floating-point reference, `vs_current` to μ-law.
Interpret small differences cautiously, especially on repeated short notes.

The supplemental NMR estimate uses 1024-sample Hann windows, a 256-sample
hop and approximate Bark-band masking. It assumes 90 dB SPL at unit RMS
after applying the common per-note gain. It takes the worst band in each
frame, then the 95th percentile across frames. Positive values flag possible
exposure of the error, not proof that it is audible. No temporal masking
or stereo perception is modeled. The listening page uses the stereo WAVs.

The adaptive experiment is separate from the original A/B page. It checks
the root and two endpoints within ±5 semitones, clipped to the nearest-zone
range. CELLO runs through both GURDY and BOW; BASSBOW uses the dry loop.
Try static shaping (-0.95) before promoting a failing zone to 5 bits.
Replay the mixed bank and require every probe to exceed the threshold.
`mixed.csv` records the baseline 4-bit and final scores. A passing run emits
`mixed.adpcm` plus a host-only JSON index. The printed bank-wide size is
a projection from promoting whole banks, not a second listening test.

## Device simulator

With the device toolchain and SDK configured, from the repository root:

```sh
G1_XQ=build/xq ./build.sh --freertos --forth --release 0.2.0
python3 tests/xq_reader.py build/freertos-forth-xq/core build/xq
G1_BENCH_CC=1 ./build.sh --freertos --forth --release 0.2.0
G1_BENCH_CC=1 G1_XQ=build/xq ./build.sh --freertos --forth --release 0.2.0
python3 tools/bench_xq.py build/fm1-emu-0.6.0-linux-x86_64/fm1-live --baseline
```

The `-cc` variants are simulator fixtures: TRS CC116/117 turn the preset
and algorithm encoders. Use only the normal build for hardware. The test
boots fresh per case and checks the selected preset and all eight voice
tags against the matching ELF and RAM dump. It exercises two chord attacks,
held playback, releases and retriggering with the display running. The
`starved` counter measures late refills. `pf_audio_max` measures the
longest audio callback in µs (256 frames at 44.1 kHz), not interrupt latency.

The staged XQ bank lives in read-only firmware flash. The host generates a
4-bit transition table (signed delta and next step) and a scale per zone.
The device reads packed codes at
the current phase, retaining the predictor and IMA index per reader; the
loop point restarts from its own block header. No decoded bank is resident.

The scalar prototype missed deadlines in six high-register BARD cases.
With three-code batching the dual-core Forth simulator fixture passed 34
eight-voice cases with no late halves or event overflows. Longest callback:
5048 µs on SHAWM (MIDI 110–117), versus 5805 µs available. These are short
simulator tests, not a bound for arbitrary projects or physical hardware.

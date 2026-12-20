# Signed 16-bit delay storage experiment

Baseline: G1 `6357792`, 44.1 kHz. A smaller delay sample would save 32,768
bytes in TWANG/BARD and 24,012 in SPACE. ECHO already stores signed 16-bit
samples. These are storage deltas, not measured increases in usable device RAM.

**Decision: keep FP32 for both.** The extra precision matters inside these
feedback loops even though final playback need not be floating point.

## Results

| Write location | FP32 absolute peak | Integer counts per unit |
|---|---:|---:|
| Primary string | 2.316711 | 10,001 |
| Secondary string | 3.124890 | 7,414 |
| Comb | 1.238640 | 18,705 |
| First all-pass | 2.661018 | 8,707 |
| Second all-pass | 4.304487 | 5,382 |

These are internal amplitudes, not DAC levels. Simply treating all samples
as normalized to ±1 would clip. With separate scales there were no out-of-range
writes across 162 comparison rows, including the independent resonant tone.
Truncation reduced the full-scale swept sine's wet tail from −42.83 to
−52.54 dBFS in the final second (DC removed). Agreement for the ten
dry, eight-voice chord tests was 49.17–66.49 dB for nearest rounding (six
below 60 dB) and 28.95–41.84 dB for truncation (all below). Isolated SPACE
on the full-scale sweep reached 68.12 dB for rounding but only 50.73 dB for
truncation. Comparing just the loud attack would miss the decay problem.

In a separate check without probes, the last two seconds of each take were
mean-centered per channel before computing stereo RMS. The frequency is the
largest left-channel FFT bin for the rounded candidate (0.5 Hz resolution).

| Stimulus | FP32 dBFS | Nearest dBFS | Truncate dBFS | Nearest peak |
|---|---:|---:|---:|---:|
| BARD HARP, held MIDI 60, seconds 8–10 | silent | −50.02 | silent | 262.5 Hz |
| TWANG TWELVE, same hold | −73.53 | −57.11 | silent | 525 Hz |
| SPACE, full impulse, seconds 28–30 | −266.36 | −67.37 | silent | 276.5 Hz |

These are oscillations, not just DC. Attenuation reduces old errors, but each
write quantizes again. For example, even a simple feedback gain of 0.975 maps
19 integer counts to 18.525, which rounds back to 19. Truncation removes the
residual at the cost of suppressing legitimate quiet signals. Neither method
passed the audio screen, so no device timing or listening claim is made.

## Reproduce

Run `python3 tests/delay.py` at the G1 root with a C99 compiler, `patch` and
NumPy. The script applies `tests/delay.patch` to a temporary copy under `build/`.
It verifies that instrumenting the floating-point writes leaves calibration
audio unchanged, prints peaks and scales, and writes `build/delay-results.csv`.
Only the selected delay arrays change format; interpolation, filtering,
feedback, mixing and gain remain FP32. Compile-time switches are confined to
the experiment. Rounding is nearest with ties away from zero; the alternative
truncates toward zero. Both saturate before converting to signed integers.

Each take runs in a fresh process. Calibration uses the ten plucked algorithms
with changing eight-note chords, ECHO and SPACE at maximum, plus a full-scale
impulse and swept sine through isolated SPACE. For each of the primary string,
secondary string, comb and two all-pass stages, the scale is the integer part of
`32767 / (peak × sqrt(2))`. There is no gain adaptation during playback.

| Preset | Mode | Stimulus |
|---|---|---|
| 8 TWANG, 12 BARD | 0 | MIDI 60, hold two seconds then release for three |
| 8, 12 | 1, 2 | Chords over three seconds, one second release, dry or with effects |
| 8, 12 | 3 | Ten-second hold to expose quiet recirculation |
| 0 isolated SPACE | 0 | Impulse, 30 seconds total |
| 0 isolated SPACE | 1, 2 | One-second sweep or first-comb resonant tone, then four seconds of silence |

`level` is MIDI velocity for instruments and attenuation in dB for SPACE.
Velocity changes downstream gain and filtering; the late held-note windows
exercise low-level string feedback. The isolated effect removes the dry input.
The resonant tone is a stress case outside calibration, not evidence that a
particular preset drives the effect that hard.

`snr` compares reference RMS to difference RMS over the first two seconds
(one for isolated SPACE). `active`, `mid` (seconds 3–4), `last` (last second,
per-channel mean removed) and `dc` (last-second mean) are dBFS, with `ref_`
columns for FP32. The floor is −300 dBFS. The five lane counts report
out-of-range writes only for the enabled subsystem. A held note's last second
is not a silence measurement.

Screen the two conversions independently. Reject on clipping, less than
60 dB agreement on loud active signals, loss of a quiet response, or sustained
residual above −90 dBFS after the reference has faded. Passing this screen
would still require matched listening, decay and pitch checks, and device
deadline measurements before enabling a conversion.

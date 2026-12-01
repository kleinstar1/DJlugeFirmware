# Beat Detector Algorithm

This document describes only the signal-analysis algorithm: how an audio waveform becomes a tempo estimate, a
confidence score, and beat phase. It does not cover audio routing, Deluge controls, display code, tempo synchronization,
or MIDI behavior.

## 1. Build an onset-strength signal

The analysis stream is mono at 22,050 samples per second. It is divided into overlapping frames of 1,024 samples,
advanced by 256 samples each time (about 11.6 ms). Each frame is multiplied by a Hann window before its real FFT is
calculated.

For each frequency bin other than DC and the Nyquist bin, the algorithm estimates magnitude from the absolute real
and imaginary components. It compares each bin with the previous frame and adds only positive changes. This positive
spectral flux emphasizes new energy, such as a kick or snare attack, rather than energy that simply continues.

To keep one part of the spectrum from dominating every other part, bins are also grouped into four ranges
(approximately 22–237 Hz, 258–990 Hz, 1–3 kHz, and 3–11 kHz). Each range's flux is normalized by its own current
magnitude when that range contributes at least 1/64 of the frame's magnitude. The active-range average is combined
with broadband-normalized flux. This lightweight multi-band onset measure does not assume that kick, snare, or
hi-hat energy is always the most useful source.

The most recent 640 onset values form a rolling history, representing roughly 7.4 seconds of rhythmic activity.
Scanning waits for four periods at the slow end of the selected BPM range, capped at about four seconds of onset
history, before starting the first candidate search. This is roughly 1.7 seconds for the high range, 2.7 seconds for
the mid range, and 4 seconds for the low range; candidate stability scans follow that initial wait.

## 2. Search candidate beat periods

The detector searches a bounded tempo interval. Each tempo corresponds to a lag in the onset history: a slower tempo
has a longer lag. The allowed minimum and maximum lags are calculated from the selected BPM boundaries, so candidates
outside that interval are not considered. A scan waits until the history spans four periods at the slow end of the
allowed interval, capped near four seconds, giving each candidate more repetitions to compare.

Before comparison, the mean onset value is removed from the history and negative values are treated as zero. For
each allowed lag, the algorithm compares the onset sequence with a copy delayed by that lag. It calculates a
normalized correlation score:

`score = 2 × correlation / (current energy + delayed energy)`

The score is scaled to 0–1000. A high score means that onset activity tends to recur at that period; it does not
measure loudness.

## 3. Resolve competing periods

The strongest repeating period is not always the musical beat. A kick may recur twice per beat, or every other beat
may be emphasized. To reduce these half-time and double-time errors, the algorithm also compares the accumulated
onset energy in alternating periods:

- A candidate around twice the currently tracked tempo is penalized according to how uneven those alternating
  periods are.
- A candidate around half the currently tracked tempo receives a fixed penalty.
- While locked, candidates that differ substantially from the current tempo receive a smaller continuity penalty.
- If the best candidate is near the current tempo's local lag, that local candidate may be retained when its score
  is competitive. This discourages abrupt jumps caused by a temporarily stronger harmonic or subdivision.

When scores tie, the longer lag (slower tempo) is preferred. After choosing a lag, the scores at that lag and its
neighbors are used for parabolic interpolation, giving a fractional-lag estimate rather than limiting tempo to
integer lag steps.

The tempo is calculated from the analysis rate, frame hop, and refined lag:

`BPM = 60 × 22,050 / (256 × lag in frames)`

## 4. Confidence and lock stability

The selected correlation score, scaled from 0–1000, provides a raw 0–100 quality value. The detector also finds the
strongest separate local correlation peak, ignoring the selected peak and its immediate neighboring lag bins. Peak
contrast is the percentage by which the selected peak exceeds that competitor. Confidence is the lower of raw quality
and peak contrast. A strong peak is therefore not treated as highly confident when another tempo candidate is nearly
as strong. Contrast is floored at zero when the competing peak is equal to or stronger than the selected peak. By
default, a lock is acquired only after confidence reaches 45 for three consecutive candidate scans.
Each qualifying refined lag must also stay within half a lag frame of the preceding qualifying scan; otherwise the
stability count restarts. The confidence calculation itself is unchanged by the diagnostic tuning controls.

While locked, the detector retains lock when confidence remains above its retained-confidence threshold. The default
threshold is 30. If confidence stays below it for the configured number of consecutive scans, lock is dropped; the
default is eight scans. For testing, the retained-confidence threshold can be varied from 20–40 and unlock
confirmations from 8–16. Initial lock confidence can be varied from 40–65 (default 45), and stable scan count from
3–8 (default 3). These controls are RAM-only and do not alter the underlying confidence score.

Small candidate changes are accepted and smoothed: the candidate contributes one quarter of the next estimate and the
previous tempo contributes three quarters. A candidate more than 2% away from the current estimate must remain within
half a lag frame for the configured STABILITY number of consecutive scans before it is accepted. A confidence drop
resets this pending candidate count. This avoids moving the estimate toward a one-scan competing period without
changing the confidence formula or retained-lock thresholds.

Automatic BPM application is independent of detector lock. Turning application back on clears the onset-history and
candidate buffers, but preserves the current lock, displayed estimate, and phase. A fresh history window and
consistent candidates are required before the new BPM is transferred.

## 5. Estimate beat phase

Once tempo is locked, the onset history is folded into phase positions across up to the latest four beat periods.
Onset energy is accumulated at each phase position; the strongest position estimates where the beat falls within the
cycle.

As new frames arrive, phase advances according to the current beat period. The latest phase estimate is compared
with the running phase using the shortest wrapped distance around the beat cycle, and one quarter of that error is
applied. This gradually corrects phase without snapping it to every individual onset.

## 6. Silence

Frames with very low average signal energy are treated as silence. After roughly half a second of sustained silence,
the onset history and tempo/phase lock are cleared. This prevents a previous estimate from being held indefinitely
after the rhythmic signal has stopped.

## 7. Known reliability limitations

Confidence now reflects separation from the strongest distinct correlation peak, but it still cannot prove which
metrical level a listener intends. If a track has equally strong pulses at both a beat and half-beat interval, the
signal may not contain enough evidence to distinguish them. The detector should be treated as uncertain in that case,
not as having established the musical beat. A wrong candidate that remains isolated and stable can still pass.

The longer initial window reduces decisions made from only a few repetitions. The history still holds up to about
7.4 seconds; the first scan now waits for four slow-end periods, capped near four seconds. Lock confirmations are
successive scans over overlapping history, not fully independent observations. Requiring lag consistency rejects
candidates that jump between periods, but a strong, consistently wrong subdivision can still pass. Raising
STABILITY therefore adds settling time and rejects more transient candidate changes; it does not establish that the
selected period is the musical beat.

There is no demonstrated interpolation arithmetic defect: the parabolic refinement uses neighboring raw correlation
scores and is bounded to half a lag. Confidence now includes local-peak competition, but harmonic and long-term
metrical ambiguity remain. Evaluating multiple independent onset functions and requiring agreement across them, as
larger offline beat trackers do, remains a possible future improvement. It needs controlled kick-only, filtered-kick,
snare-only, and percussion-only recordings across the supported ranges before changing the scoring model further.

## 8. Research references

- [librosa beat tracking](https://librosa.org/doc/0.11.0/generated/librosa.beat.beat_track.html) describes measuring
  onset strength, estimating tempo from onset correlation, and selecting beats with dynamic programming.
- [librosa onset strength](https://librosa.org/doc/0.11.0/generated/librosa.onset.onset_strength.html) documents
  positive spectral differences with frequency-local maximum filtering; its default feature is a log-power Mel
  spectrogram.
- [librosa tempograms](https://librosa.org/doc/0.11.0/generated/librosa.feature.tempogram.html) describes local
  autocorrelation of onset envelopes and separate tempograms for multi-band onset input.
- [Essentia BeatTrackerMultiFeature](https://essentia.upf.edu/reference/std_BeatTrackerMultiFeature.html) combines
  complex spectral difference, energy flux, Mel spectral flux, beat emphasis, and information-gain features, then
  selects among beat candidates. This firmware uses a lighter band-balanced flux and a single autocorrelation
  tracker; it does not implement Essentia's multi-feature candidate agreement.
- [Essentia TempoTapDegara](https://essentia.upf.edu/reference/std_TempoTapDegara.html) describes autocorrelation
  over six-second frames, a tempo preference curve, and temporal period tracking. It reinforces the value of
  multi-second evidence and tempo-ambiguity handling; it is not the algorithm used here.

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

Flux is normalized by the frame's total spectral magnitude and scaled to an onset value from 0 to 255. The most
recent 640 onset values form a rolling history, representing roughly 7.4 seconds of rhythmic activity.

## 2. Search candidate beat periods

The detector searches a bounded tempo interval. Each tempo corresponds to a lag in the onset history: a slower tempo
has a longer lag. The allowed minimum and maximum lags are calculated from the selected BPM boundaries, so candidates
outside that interval are not considered. A scan waits until the history spans at least two periods at the slow end of
the allowed interval, giving each candidate enough repetitions to compare.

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

The selected correlation score, scaled from 0–1000, becomes a 0–100 confidence value. By default, a lock is acquired
only after confidence reaches 45 for three consecutive candidate scans. Each qualifying refined lag must also stay
within half a lag frame of the preceding qualifying scan; otherwise the stability count restarts. The confidence
calculation itself is unchanged by the diagnostic tuning controls.

While locked, the detector retains lock when confidence remains above its retained-confidence threshold. The default
threshold is 30. If confidence stays below it for the configured number of consecutive scans, lock is dropped; the
default is eight scans. For testing, the retained-confidence threshold can be varied from 20–40 and unlock
confirmations from 8–16. Initial lock confidence can be varied from 40–65 (default 45), and stable scan count from
3–8 (default 3). These controls are RAM-only and do not alter the underlying confidence score.

When a candidate is accepted while locked, its tempo contributes one quarter of the next estimate and the previous
tempo contributes three quarters. This smoothing limits jitter while still allowing the estimate to follow genuine
tempo changes.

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

The confidence value is the selected candidate's raw normalized autocorrelation score divided by ten. It is not a
measure of how much better that candidate is than competing periods, and it does not prove that the selected period
is the musical beat rather than a repeating subdivision. In addition, candidate selection applies octave and
continuity penalties, but the confidence value is taken from the unadjusted score. Initial lock acquisition has no
previous-tempo continuity information and can therefore confidently lock to a strong subdivision.

The history holds up to about 7.4 seconds, but scanning starts as soon as it contains two periods at the slow end of
the selected range. In the 140–240 BPM range that minimum is about 0.86 seconds. Lock confirmations are successive
scans over heavily overlapping history, not independent observations. Requiring lag consistency rejects candidates
that jump between periods, but a strong, consistently wrong subdivision can still pass. Raising STABILITY therefore
adds some settling time and rejects more transient candidate changes; it does not establish that the selected period
is the musical beat.

There is no demonstrated interpolation arithmetic defect: the parabolic refinement uses neighboring raw correlation
scores and is bounded to half a lag. However, the candidate and its confidence are both based on those raw scores,
even when adjusted scores were used to select the lag. A useful next algorithm iteration is to evaluate the final
candidate against competing local and harmonic periods, require consistent candidate tempo across less-overlapping
history, and derive confidence from the final adjusted score plus that competition. These changes need controlled
kick-only, filtered-kick, and percussion-only recordings across the supported ranges before tuning thresholds; no
such signal set is currently available, so the detector thresholds and scoring were not changed here.

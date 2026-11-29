# DJLuge technical notes

Status: Stages 1 and 2 are implemented. DJ mode is volatile and starts off after reboot.

## Stage 2 beat detector

- While DJ mode is active, the audio engine taps raw interleaved SSI RX samples, downmixes them immediately, and copies mono samples into a fixed SPSC queue. This is independent of input-monitoring state; no later code reads the SSI RX ring for detection.
- The tap downmixes stereo and averages each pair of 44.1 kHz samples into the detector's 22.05 kHz stream. Queue overflow is detected and clears the detector history rather than joining discontinuous audio.
- A low-priority cooperative task consumes at most one 256-sample hop, performs at most one 1024-point NE10 FFT, and evaluates at most one bounded autocorrelation lag per call. FFT configuration is obtained before tasks start; all working buffers and histories are fixed-size.
- Positive spectral flux feeds a 640-hop onset history (about 7.4 seconds). The detector constrains autocorrelation by the selected range: LOW 45–95 BPM, MID 90–150 BPM, HIGH 140–240 BPM. Lock/unlock hysteresis, onset-pattern weighting, continuity, and a smoothed phase estimate reduce false and octave-related transitions.
- The temporary screen is exposed at **Community Features > DJLuge > Beat Detector** while DJ mode is on. It shows detected BPM, applied BPM, confidence, phase progress, and the selected tuning parameter. Seven-segment hardware cycles status, detected BPM, applied BPM, confidence, phase, and the selected parameter. The upper Gold MOD encoder selects RET CONF, UNLOCK, LOCK CONF, or STABILITY; the lower Gold MOD encoder adjusts the selected value. Their raw quadrature edges are accumulated into full encoder turns before dispatch, bypassing normal UI modulation only while the diagnostic is active. The values are volatile and reset on exit or restart. Press BACK to exit; in a horizontal menu, select the entry again to dismiss it.
- Initial lock confidence is tunable from 40–65 (default 45), and required stable scans from 3–8 (default 3). The existing lock-confirmation counter is reused: a candidate scan must meet the selected confidence threshold and its refined lag must remain within half a lag frame of the previous qualifying scan. A larger stability count therefore also requires period consistency; it is not an independent confidence score.
- When the configured number of consecutive candidate scans meet LOCK CONF and remain within half a lag frame of the preceding candidate, the detector transfers the BPM to the active song once using `Song::setBPM(..., false)`. It does not chase later tempo estimates while that lock remains active. A transfer waits while there is no active song or an external clock is active. The last transferred BPM remains available for diagnostics after unlock, silence, or DJ mode being turned off; it resets on reboot.
- The detector does not emit MIDI clock or synchronize beats. The diagnostic renderer runs in its own UI task and is independent of audio/DSP processing.

For the signal-analysis stages, known confidence limitations, and tempo/phase estimation logic, see [beat_detector_algorithm.md](./beat_detector_algorithm.md).

## Milestone 1 implementation

- `src/deluge/dj_mode.h/.cpp` exposes `deluge::dj_mode::isEnabled()` and `toggle()`. Its state is an ordinary in-memory boolean and is not saved.
- `Buttons::buttonAction()` in `src/deluge/hid/buttons.cpp` recognizes SHIFT + AFFECT ENTIRE + TEMPO_ENC before UI dispatch. It buffers up to 12 events for 1000 ms, allows any press order, and toggles only when all three buttons are physically down and their press times are within the window.
- Failed or interrupted candidates replay through the regular dispatcher in original order with the chord buttons' historical states restored for each event. Non-chord button input, pad input, encoder movement, timeout, and the safety “no presses” notification flush the pending sequence. If the fixed buffer fills, it replays and abandons that attempt.
- A completed chord consumes its events and latches until all three keys are released. After a failed attempt with a chord key still held, recognition also waits for all three keys to be released before starting another attempt.
- The OLED overlay uses a separate canvas and timer, draws the same record/needle helper as the unchanged startup splash, and labels the state `DJ MODE ON` or `DJ MODE OFF` for one second. On seven-segment hardware it shows `ON`/`OFF` instead.
- The TAP LED blinks once for confirmation unless its LED blink or MIDI Learn flash is already active. This avoids replacing existing tap-tempo/MIDI Learn feedback; the display confirmation still appears.

## Button handling findings

PIC button edges are read in `readButtonsAndPads()` (`src/deluge/deluge.cpp`) and passed to `Buttons::buttonAction()`. That dispatcher updates `buttonStates` before running global handling and then forwards the event to `getCurrentUI()->buttonAction()`. Button state is therefore available centrally, but there is no shared chord-recognition or event-buffering layer; existing combinations check `Buttons::isButtonPressed()` directly.

The requested “BPM” control is the `TEMPO_ENC` press (`src/deluge/hid/button.h`). A last-button-only check is unsafe: the earlier `AFFECT_ENTIRE` press can toggle song/clip `affectEntire` state in views, and `SHIFT + TEMPO_ENC` currently clears tempo automation in `Buttons::buttonAction()`.

The dispatcher buffers candidate events so `AFFECT_ENTIRE` and `TEMPO_ENC` do not run their individual actions if the chord succeeds. Replay temporarily restores the prior chord-button state and advances it event by event; other button events force a flush first. A sticky Shift state alone does not count: the recognizer uses physical button edges. The 1000 ms window begins with the first chord-button press, and the three keys must overlap to complete the chord.

## Record overlay and TAP LED

The startup record and mode overlay share a canvas-based record/needle drawing helper in `oled.cpp`. The startup splash keeps its existing dedicated canvas, content, and timer; the DJ overlay uses a separate canvas and takes display priority only while active.

`IndicatorLED::TAP_TEMPO` is already shared: `PlaybackHandler::setLedStates()` sets it to the metronome state, tap-tempo presses blink it, and MIDI Learn can flash it. A steady DJ-mode indication would conflict with existing feedback, so DJ mode uses only a brief confirmation blink and skips that blink when the TAP LED is already in use.

## Tempo display investigation

- `Song::timePerTimerTickBig` is a 64-bit Q32.32 fixed-point timer-tick duration. `Song::calculateBPM()` and `PlaybackHandler::calculateBPM()` return `float`.
- `Song::setBPM()` records tempo automation as BPM multiplied by 100, so hundredth-BPM precision is already represented. The underlying tick duration has finer fractional precision.
- OLED tempo formatting remains centralized in `PlaybackHandler::getTempoStringForOLED()`. In DJ mode it displays exactly one decimal, including trailing zeroes, below 1000 BPM; 1000 BPM and above retain integer formatting. Outside DJ mode, the existing formatting is unchanged.
- In DJ mode, `PlaybackHandler::commandEditTempoFine()` adjusts tempo by 0.1 BPM per encoder step and immediately calls the display path. Fine-mode behavior outside DJ mode and coarse tempo adjustments remain unchanged.
- The OLED session/arranger tempo row in `SessionView::displayTempoBPM()` uses the existing 7-pixel icon slot beside the right-aligned tempo string. The 128-pixel row's existing clear region reserves six text characters plus that slot, enough for the longest one-decimal value (`1000.0`) and the icon. DJ mode draws a compact version of the startup record's circle-and-tonearm motif there; the large startup graphic is not scaled into the small slot. Normal mode still draws the metronome bitmap. The DJ-mode cache in `SessionView` ensures both mode toggles and changes to the displayed tenth trigger a redraw.
- The seven-segment path is separate in `PlaybackHandler::displayTempoBPM()`. Its four digits and decimal-point mask can show one decimal through 999.9 BPM; shorter values use fewer digit positions so leading zeroes do not crowd the number. When tenths would round to 1000.0, it switches to integer formatting because a decimal would exceed the four-digit capacity. There is no separate seven-segment icon area, so the record symbol is OLED-only.
- The internal tempo representation and calculations are unchanged; `Song::setBPM()` already supports hundredth-BPM precision. MIDI clock behavior is unchanged.

## Deferred work

External MIDI clock handling is unchanged. Before synchronization work, trace incoming MIDI clock handling and the `PlaybackHandler` external-clock state so DJ mode can override synchronization without disrupting normal mode. The Beat Detector entry is a temporary development diagnostic and should be replaced or removed in a later presentation stage.

## Documentation location

The repository has developer notes under `docs/dev/`. This project uses the explicitly requested `docs/development/DJLuge/` folder, with this technical note and `user.md`; keep both updated as implementation progresses.

# DJLuge technical notes

Status: Milestones 1 and 2 are implemented. DJ mode is volatile and starts off after reboot.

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

External MIDI clock handling is unchanged. Before synchronization work, trace incoming MIDI clock handling and the `PlaybackHandler` external-clock state so DJ mode can override synchronization without disrupting normal mode. Community Menu integration is also deferred.

## Documentation location

The repository has developer notes under `docs/dev/`. This project uses the explicitly requested `docs/development/DJLuge/` folder, with this technical note and `user.md`; keep both updated as implementation progresses.

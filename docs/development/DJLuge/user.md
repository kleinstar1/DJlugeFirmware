# DJLuge user notes

Status: Stages 1 and 2 implemented.

## Purpose

DJLuge is intended to make the Deluge usable as a global DJ instrument alongside conventional DJ equipment, with tempo synchronization and DJ-oriented controls.

## Controls and behavior

- Press **SHIFT + AFFECT ENTIRE + TEMPO_ENC** to toggle DJ mode. This means holding the three buttons together; they can be pressed in any order, with all presses occurring within about 1000 ms.
- DJ mode will start **off** after each reboot.
- A record graphic and `DJ MODE ON` or `DJ MODE OFF` message appear briefly on OLED. Seven-segment hardware displays `ON` or `OFF`.
- The TAP LED blinks once to confirm a toggle unless it is already being used for tap-tempo or MIDI Learn feedback.
- On OLED session/arranger screens, DJ mode replaces the metronome icon beside the BPM with a small record-and-needle symbol. BPM below 1000 is shown to one decimal place, including trailing zeroes (for example, `124.0` or `124.5`); 1000 BPM and above remain integer-formatted.
- Fine-mode tempo encoder turns adjust by 0.1 BPM while DJ mode is active and update the display immediately. Outside DJ mode, the existing fine adjustment remains unchanged.
- Seven-segment hardware has no icon beside its tempo readout. Its tempo popups show one decimal through 999.9 BPM; when tenths would round to 1000.0, they switch to integer formatting.
- When DJ mode is off, the metronome icon and normal BPM formatting are restored.

External MIDI clock behavior is unchanged. Beat Range remains a DJLuge settings option.

## Temporary beat-detector diagnostic

With DJ mode on, open **Community Features > DJLuge > Beat Detector**. The OLED shows input state, BPM (only when
locked), confidence, phase, selected range, and a BACK-to-exit hint. On seven-segment hardware, the display cycles
through status, range, BPM, confidence, and phase. Press BACK to leave the view; in a horizontal menu, select the
Beat Detector entry again.

Hardware check using only the Deluge controls and screen:

1. Turn DJ mode on with **SHIFT + AFFECT ENTIRE + TEMPO_ENC**, then open the diagnostic view.
2. With no signal on Line In (or a silent source), wait about one second. Confirm `NO INPUT`, `--.-` BPM, and zero
   confidence.
3. Connect a rhythmic Line In source within the selected range, leaving input monitoring off. The display should move
   to `SEARCHING`, then `LOCKED` after enough onset history accumulates (allow a few seconds); check that BPM,
   confidence, and phase update.
4. Change Beat Range from the DJLuge submenu and check that the displayed range changes and detection searches within
   that range.
5. Stop the input signal. After the silence timeout, confirm the detector returns to `NO INPUT` and clears BPM rather
   than retaining the previous estimate. Press BACK to exit the diagnostic.

See [technical.md](./technical.md) for the architecture investigation and implementation notes.

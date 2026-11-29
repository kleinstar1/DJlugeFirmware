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

With DJ mode on, open **Community Features > DJLuge > Beat Detector**. The OLED shows input state, Detected BPM
(only when locked), Applied BPM (the last BPM transferred to the active song), confidence, a phase progress bar,
and the selected temporary tuning parameter. Before the first successful transfer, Applied BPM is unavailable.
Seven-segment hardware cycles through status, Detected BPM (`d`), Applied BPM (`a`), confidence, phase, and the
selected parameter (`r` for retained confidence, `u` for unlock confirmations, `c` for lock confidence, `s` for
stability). Press BACK to leave the view; in a horizontal menu, select the Beat Detector entry again.

The detector transfers BPM once when it first acquires a stable lock. It does not continuously move the song tempo
as estimates change while locked. Applied BPM remains unchanged when confidence drops, input stops, or DJ mode is
turned off; turning DJ mode off and on starts a fresh measurement, and a newly acquired lock can update Applied BPM.
Transfer waits while an external clock is active.

While the diagnostic is open, turn the **upper Gold encoder** to select **RET CONF**, **UNLOCK**, **LOCK CONF**, or
**STABILITY**; turn the **lower Gold encoder** to adjust the selected value. A highlighted `SET ...` notice shows the
selected parameter and current value. RET CONF ranges from 20–40 (default 30) and controls lock retention. UNLOCK
ranges from 8–16 (default 8) and controls consecutive weak scans before lock loss. LOCK CONF ranges from 40–65
(default 45) and controls initial lock acquisition confidence. STABILITY ranges from 3–8 (default 3) and controls
how many consecutive scans must meet LOCK CONF and stay within half an autocorrelation lag frame of the previous
candidate period. These testing values take effect immediately and reset to defaults when the diagnostic is exited
or restarted.

Hardware check using only the Deluge controls and screen:

1. Turn DJ mode on with **SHIFT + AFFECT ENTIRE + TEMPO_ENC**, then open the diagnostic view.
2. Before any successful lock, with no signal on Line In (or a silent source), wait about one second. Confirm
   `NO INPUT`, unavailable Detected and Applied BPM, and zero confidence.
3. Connect a rhythmic Line In source within the selected range, leaving input monitoring off. The display should move
   to `SEARCHING`, then `LOCKED` after enough onset history accumulates (allow a few seconds). Confirm Detected BPM
   and confidence update, Applied BPM is transferred to the Deluge song tempo once, and phase updates.
4. Turn the upper Gold encoder to select each tuning parameter; turn the lower Gold encoder to adjust it. Confirm the
   screen identifies the selection and changed value, and verify limits: RET CONF 20/40, UNLOCK 8/16, LOCK CONF
   40/65, and STABILITY 3/8.
5. Press BACK to exit and reopen the diagnostic. Confirm the temporary values have returned to 30, 8, 45, and 3.
6. Stop the input signal. After the silence timeout, confirm the detector returns to `NO INPUT`, Detected BPM becomes
   unavailable, and Applied BPM remains at the last transferred value. Turn DJ mode off and on, provide a new signal,
   and confirm a later stable lock can update Applied BPM. Press BACK to exit the diagnostic.

See [beat_detector_algorithm.md](./beat_detector_algorithm.md) for the detection algorithm, and
[technical.md](./technical.md) for the architecture investigation and implementation notes.

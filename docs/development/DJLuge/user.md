# DJLuge user notes

Status: Milestones 1 and 2 implemented.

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

External MIDI clock behavior is unchanged, and there is no configuration menu yet.

See [technical.md](./technical.md) for the architecture investigation and implementation notes.

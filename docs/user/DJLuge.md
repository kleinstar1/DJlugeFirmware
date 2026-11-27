# DJLuge

## Toggle DJ mode

Press **SHIFT + AFFECT ENTIRE + TEMPO_ENC** together, in any press order within about 1000 ms. DJ mode starts off after reboot. A brief screen message confirms the change; the TAP LED also blinks unless it is already indicating tap-tempo or MIDI Learn activity.

## Tempo display

On OLED session and arranger screens, DJ mode replaces the metronome icon beside the BPM with a small record-and-needle symbol. BPM below 1000 is displayed to one decimal place, including trailing zeroes (for example, `124.0` or `124.5`). At 1000 BPM and above, the display uses integer formatting.

When the tempo encoder is in fine mode, each turn changes tempo by 0.1 BPM in DJ mode, and the display updates immediately. Fine-mode behavior outside DJ mode is unchanged.

Seven-segment hardware has no icon beside the tempo readout. Its tempo popups show one decimal through 999.9 BPM; when tenths would round to 1000.0, they switch to integer formatting.

When DJ mode is off, the metronome icon and normal BPM formatting are restored.

DJ mode does not currently change external MIDI clock behavior or provide a configuration menu.

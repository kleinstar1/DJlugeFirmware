# DJLuge

## Toggle DJ mode

Press **SHIFT + AFFECT ENTIRE + TEMPO_ENC** together, in any press order within about 1000 ms. DJ mode starts off after reboot. A brief screen message confirms the change; the TAP LED also blinks unless it is already indicating tap-tempo or MIDI Learn activity.

## Tempo controls and indicators

On OLED Session and Arranger screens, DJ mode displays separate external-record and internal-metronome indicators beside the BPM. The record circle is empty without a lock and flashes its needle on detected beat-phase events while locked. The metronome symbol remains visible and flashes on internal Deluge quarter-note beats. BPM below 1000 is displayed to one decimal place, including trailing zeroes (for example, `124.0` or `124.5`). At 1000 BPM and above, the display uses integer formatting.

In DJ mode, turn the tempo encoder during internal-clock playback for a temporary ±0.1 BPM nudge per step. Clockwise speeds up; counterclockwise slows down. After turning stops, playback eases back to its underlying tempo. Press and turn the tempo encoder to change the base BPM permanently by 0.1 BPM per step. Hold **SHIFT**, then press and turn it for permanent 1.0 BPM steps. Press the tempo encoder without turning to toggle automatic application of the Line In BPM. The OLED briefly shows `AUTO BPM ON` or `AUTO BPM OFF`.

**TAP_TEMPO + tempo-encoder rotation** continues to display or adjust the swing interval. Turning the tempo encoder without its button is a temporary nudge only while the internal clock is playing.

Automatic BPM OFF leaves Line In detection and beat-phase tracking active, but stops detected BPM transfers to Deluge. The diagnostic's last applied BPM remains available and does not change during OFF or a confidence drop. Turning it back ON clears the detector's onset-history window while preserving its existing lock and phase; BPM transfer waits for fresh history and consistent candidates.

## Beat-quantized restart

With DJ mode on in Session or Arranger view and the Line In beat detector locked, hold **SHIFT** and then press **PLAY** to arm a one-shot restart on the next beat predicted by the detector's locked phase. Press the same chord again to cancel. The existing **X_ENC + PLAY** restart remains unchanged.

The OLED shows `WAITING FOR BEAT / NEXT BEAT...` while armed. It shows a brief cancellation message if the detector is not locked, loses lock, or no beat arrives within five seconds. The restart is cancelled rather than deferred if external clock is active or arrangement recording is underway.

This uses the detector's estimated beat phase, not arbitrary audio transients. Its event resolution is one analysis hop (about 11.6 ms at the detector's 22.05 kHz analysis rate), plus task scheduling delay. A strong subdivision or an incorrectly locked beat candidate can therefore still cause a musically incorrect restart; the detector does not guarantee sample-accurate or downbeat detection.

## Beat detector diagnostics

Open the DJLuge beat-detector diagnostic screen to view detected BPM, last applied BPM, confidence, phase, and the active tuning value. The horizontal encoder selects RET CONF, UNLOCK, LOCK CONF, or STABILITY; the vertical encoder changes it. The two Gold encoders also route to vertical adjustment (lower) and horizontal selection (upper). Parameter values are RAM-only and reset when the diagnostic screen stops or restarts.

Seven-segment hardware has no icon beside the tempo readout. Its tempo popups show one decimal through 999.9 BPM; when tenths would round to 1000.0, they switch to integer formatting.

When DJ mode is off, the metronome icon and normal BPM formatting are restored.

DJ mode does not provide a configuration menu.

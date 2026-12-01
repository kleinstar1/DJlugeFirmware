/*
 * Copyright © 2014-2023 Synthstrom Audible Limited
 *
 * This file is part of The Synthstrom Audible Deluge Firmware.
 *
 * The Synthstrom Audible Deluge Firmware is free software: you can redistribute it and/or modify it under the
 * terms of the GNU General Public License as published by the Free Software Foundation,
 * either version 3 of the License, or (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY;
 * without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License along with this program.
 * If not, see <https://www.gnu.org/licenses/>.
 */

#include "hid/buttons.h"
#include "definitions_cxx.hpp"
#include "dj_mode.h"
#include "dj_mode/beat_detector_diagnostic.h"
#include "gui/ui/audio_recorder.h"
#include "gui/ui/load/load_song_ui.h"
#include "gui/ui/ui.h"
#include "gui/ui_timer_manager.h"
#include "gui/views/arranger_view.h"
#include "gui/views/session_view.h"
#include "gui/views/view.h"
#include "model/mod_controllable/mod_controllable.h"
#include "model/settings/runtime_feature_settings.h"
#include "playback/mode/playback_mode.h"
#include "playback/playback_handler.h"
#include "processing/engines/audio_engine.h"
#include "storage/flash_storage.h"
#include <array>
#include <map>
#include <string>

#include "io/debug/log.h"

namespace Buttons {

bool recordButtonPressUsedUp;
uint32_t timeRecordButtonPressed;
bool selectButtonPressUsedUp;
/**
 * AudioEngine::audioSampleTimer value at which the shift button was pressed. Used to distinguish between short and
 * long shift presses, for sticky keys.
 */
uint32_t timeShiftButtonPressed;

/**
 * Whether or not the shift button is currently depressed (either physically or because a sticky shift has occured)
 */
bool shiftCurrentlyPressed = false;
/**
 * Whether shift should be left on during the release
 */
bool shiftCurrentlyStuck = false;
/**
 * Flag that's used to manage shift illumination. We can't directly write to the PIC in the button routines because we
 * might be in the card routine, this flag lets the main loop handle illuminating the button when required.
 */
bool shiftHasChangedSinceLastCheck;
/**
 * Flag that represents whether another button was pressed while shift was held, and therefore we should ignore the
 * release of the shift for the purposes of toggling sticky shift.
 */
bool considerShiftReleaseForSticky;
/**
 * Flag that represents whether another button was pressed while cross screen was held, and therefore we should ignore
 * the release of the cross screen for the purposes of toggling cross screen mode.
 */
bool considerCrossScreenReleaseForCrossScreenMode;

bool buttonStates[NUM_BUTTON_COLS + 1][NUM_BUTTON_ROWS]; // The extra col is for "fake" buttons

namespace {
using deluge::hid::Button;
using deluge::hid::button::AFFECT_ENTIRE;
using deluge::hid::button::SHIFT;
using deluge::hid::button::TEMPO_ENC;

constexpr std::array<Button, 3> kDJModeChordButtons{SHIFT, AFFECT_ENTIRE, TEMPO_ENC};
constexpr size_t kMaxBufferedChordEvents = 12;
constexpr uint32_t kChordRecognitionWindowMilliseconds = 1000;
constexpr uint32_t kChordRecognitionWindowSamples = kChordRecognitionWindowMilliseconds * 44;

struct BufferedButtonEvent {
	Button button;
	bool on;
};

std::array<BufferedButtonEvent, kMaxBufferedChordEvents> bufferedChordEvents{};
std::array<bool, kDJModeChordButtons.size()> chordInitialStates{};
std::array<uint32_t, kDJModeChordButtons.size()> chordPressTimes{};
std::array<bool, kDJModeChordButtons.size()> chordPressTimesValid{};
size_t numBufferedChordEvents = 0;
uint32_t chordStartTime = 0;
bool chordCandidateActive = false;
bool chordLatched = false;
bool chordBlockedUntilRelease = false;
bool replayingChordEvents = false;
bool beatRestartPlayShortcutPressed = false;
bool djTempoEncoderButtonPending = false;
bool djTempoEncoderButtonTurned = false;

bool isDJModeChordButton(Button button) {
	for (Button chordButton : kDJModeChordButtons) {
		if (button == chordButton) {
			return true;
		}
	}
	return false;
}

std::array<bool, kDJModeChordButtons.size()> getChordButtonStates() {
	std::array<bool, kDJModeChordButtons.size()> states{};
	for (size_t i = 0; i < kDJModeChordButtons.size(); i++) {
		states[i] = isButtonPressed(kDJModeChordButtons[i]);
	}
	return states;
}

void setChordButtonStates(const std::array<bool, kDJModeChordButtons.size()>& states) {
	for (size_t i = 0; i < kDJModeChordButtons.size(); i++) {
		auto xy = deluge::hid::button::toXY(kDJModeChordButtons[i]);
		buttonStates[xy.x][xy.y] = states[i];
	}
}

bool allChordButtonsReleased() {
	const auto states = getChordButtonStates();
	for (bool state : states) {
		if (state) {
			return false;
		}
	}
	chordPressTimesValid.fill(false);
	return true;
}

bool isChordCompleteWithinWindow() {
	const uint32_t now = AudioEngine::audioSampleTimer;
	for (size_t i = 0; i < chordPressTimes.size(); i++) {
		if (!chordPressTimesValid[i] || now - chordPressTimes[i] > kChordRecognitionWindowSamples) {
			return false;
		}
	}
	for (bool state : getChordButtonStates()) {
		if (!state) {
			return false;
		}
	}
	return true;
}

ActionResult dispatchButtonAction(Button b, bool on, bool inCardRoutine);

void finishChordCandidate(bool blockUntilRelease) {
	chordCandidateActive = false;
	numBufferedChordEvents = 0;
	uiTimerManager.unsetTimer(TimerName::DJ_MODE_BUTTON_BUFFER);
	chordBlockedUntilRelease = blockUntilRelease && !allChordButtonsReleased();
}

void consumeCompletedChord() {
	finishChordCandidate(false);
	chordLatched = true;
	deluge::dj_mode::toggle();
}
} // namespace

ActionResult buttonAction(deluge::hid::Button b, bool on, bool inCardRoutine) {
	const auto xy = deluge::hid::button::toXY(b);
	if (b == deluge::hid::button::TEMPO_ENC) {
		deluge::dj_mode::beat_detector_diagnostic::recordTempoButtonEvent(
		    on, isShiftButtonPressed(), isButtonPressed(deluge::hid::button::TAP_TEMPO));
	}
	const bool wasPressed = buttonStates[xy.x][xy.y];
	const bool isChordButton = isDJModeChordButton(b);

	if (!replayingChordEvents && inCardRoutine && (isChordButton || chordCandidateActive)) {
		return ActionResult::REMIND_ME_OUTSIDE_CARD_ROUTINE;
	}

	if (replayingChordEvents) {
		buttonStates[xy.x][xy.y] = on;
		return dispatchButtonAction(b, on, inCardRoutine);
	}

	if (chordLatched) {
		buttonStates[xy.x][xy.y] = on;
		if (isChordButton) {
			if (allChordButtonsReleased()) {
				chordLatched = false;
				chordBlockedUntilRelease = false;
				chordPressTimesValid.fill(false);
			}
			return ActionResult::DEALT_WITH;
		}
		return dispatchButtonAction(b, on, inCardRoutine);
	}

	if (chordBlockedUntilRelease) {
		buttonStates[xy.x][xy.y] = on;
		if (allChordButtonsReleased()) {
			chordBlockedUntilRelease = false;
			chordPressTimesValid.fill(false);
		}
		return dispatchButtonAction(b, on, inCardRoutine);
	}

	if (chordCandidateActive
	    && (!isChordButton || AudioEngine::audioSampleTimer - chordStartTime >= kChordRecognitionWindowSamples)) {
		flushPendingChordEvents();
		if (chordBlockedUntilRelease) {
			buttonStates[xy.x][xy.y] = on;
			if (allChordButtonsReleased()) {
				chordBlockedUntilRelease = false;
				chordPressTimesValid.fill(false);
			}
			return dispatchButtonAction(b, on, inCardRoutine);
		}
	}

	if (isChordButton && !chordCandidateActive && on && !wasPressed) {
		chordInitialStates = getChordButtonStates();
		buttonStates[xy.x][xy.y] = on;
		for (size_t i = 0; i < kDJModeChordButtons.size(); i++) {
			if (b == kDJModeChordButtons[i]) {
				chordPressTimes[i] = AudioEngine::audioSampleTimer;
				chordPressTimesValid[i] = true;
				break;
			}
		}
		chordStartTime = AudioEngine::audioSampleTimer;
		chordCandidateActive = true;
		numBufferedChordEvents = 0;
		bufferedChordEvents[numBufferedChordEvents++] = {b, on};
		uiTimerManager.setTimer(TimerName::DJ_MODE_BUTTON_BUFFER, kChordRecognitionWindowMilliseconds);
		if (isChordCompleteWithinWindow()) {
			consumeCompletedChord();
		}
		return ActionResult::DEALT_WITH;
	}

	if (chordCandidateActive && isChordButton) {
		buttonStates[xy.x][xy.y] = on;
		if (on && !wasPressed) {
			for (size_t i = 0; i < kDJModeChordButtons.size(); i++) {
				if (b == kDJModeChordButtons[i]) {
					chordPressTimes[i] = AudioEngine::audioSampleTimer;
					chordPressTimesValid[i] = true;
					break;
				}
			}
		}

		if (numBufferedChordEvents == kMaxBufferedChordEvents) {
			flushPendingChordEvents();
			if (chordBlockedUntilRelease) {
				buttonStates[xy.x][xy.y] = on;
				if (allChordButtonsReleased()) {
					chordBlockedUntilRelease = false;
				}
				return dispatchButtonAction(b, on, inCardRoutine);
			}
			return dispatchButtonAction(b, on, inCardRoutine);
		}

		bufferedChordEvents[numBufferedChordEvents++] = {b, on};
		if (isChordCompleteWithinWindow()) {
			consumeCompletedChord();
		}
		else if (b == TEMPO_ENC && !on && deluge::dj_mode::isEnabled() && currentUIMode == UI_MODE_NONE
		         && (getCurrentUI() == &sessionView || getCurrentUI() == &arrangerView)
		         && allChordButtonsReleased()) {
			flushPendingChordEvents();
		}
		return ActionResult::DEALT_WITH;
	}

	buttonStates[xy.x][xy.y] = on;
	return dispatchButtonAction(b, on, inCardRoutine);
}

void flushPendingChordEvents(bool inCardRoutine) {
	if (!chordCandidateActive || inCardRoutine) {
		return;
	}

	const auto actualStates = getChordButtonStates();
	const size_t numEvents = numBufferedChordEvents;
	finishChordCandidate(true);
	setChordButtonStates(chordInitialStates);
	replayingChordEvents = true;
	for (size_t i = 0; i < numEvents; i++) {
		const auto& event = bufferedChordEvents[i];
		auto xy = deluge::hid::button::toXY(event.button);
		buttonStates[xy.x][xy.y] = event.on;
		dispatchButtonAction(event.button, event.on, false);
	}
	replayingChordEvents = false;
	setChordButtonStates(actualStates);
}

namespace {
ActionResult dispatchButtonAction(deluge::hid::Button b, bool on, bool inCardRoutine) {
	using namespace deluge::hid::button;
	auto xy = deluge::hid::button::toXY(b);

	if (b == PLAY && beatRestartPlayShortcutPressed) {
		if (!on) {
			beatRestartPlayShortcutPressed = false;
		}
		return ActionResult::DEALT_WITH;
	}
	if (b == TEMPO_ENC && djTempoEncoderButtonPending && !on) {
		const bool shouldToggleAutomaticBpm = !djTempoEncoderButtonTurned;
		djTempoEncoderButtonPending = false;
		djTempoEncoderButtonTurned = false;
		if (shouldToggleAutomaticBpm && deluge::dj_mode::isEnabled()) {
			playbackHandler.toggleAutomaticBpmApplication();
		}
		return ActionResult::DEALT_WITH;
	}
	if (b == TEMPO_ENC && on && deluge::dj_mode::isEnabled() && currentUIMode == UI_MODE_NONE
	    && (getCurrentUI() == &sessionView || getCurrentUI() == &arrangerView)
	    && !isButtonPressed(TAP_TEMPO)) {
		considerShiftReleaseForSticky = false;
		considerCrossScreenReleaseForCrossScreenMode = false;
		djTempoEncoderButtonPending = true;
		djTempoEncoderButtonTurned = false;
		return ActionResult::DEALT_WITH;
	}
	if (b == PLAY && on && deluge::dj_mode::isEnabled() && isButtonPressed(SHIFT)
	    && !isButtonPressed(X_ENC) && currentUIMode == UI_MODE_NONE
	    && (getCurrentUI() == &sessionView || getCurrentUI() == &arrangerView)) {
		if (inCardRoutine) {
			return ActionResult::REMIND_ME_OUTSIDE_CARD_ROUTINE;
		}
		beatRestartPlayShortcutPressed = true;
		playbackHandler.armDJBeatQuantizedRestart();
		return ActionResult::DEALT_WITH;
	}

// This is a debug feature that allows us to output SYSEX debug logging button presses
// See contributing.md for more information
#if ENABLE_MATRIX_DEBUG
	D_PRINT("UI=%s, Button=%s, On=%d", getCurrentUI()->getUIName(), getButtonName(b), on);
#endif
	if (on) {
		// If the user presses a different button while holding shift, don't consider the shift press for the purposes
		// of toggling sticky shift.
		considerShiftReleaseForSticky = false;
		// If the user presses a different button while holding cross screen, don't consider the cross screen press for
		// for the purposes of toggling cross screen mode
		considerCrossScreenReleaseForCrossScreenMode = false;
	}

	ActionResult result;

	// See if it was one of the mod buttons
	for (int32_t i = 0; i < kNumModButtons; i++) {

		if (xy.x == modButtonX[i] && xy.y == modButtonY[i]) {

			getCurrentUI()->modButtonAction(i, on);
			goto dealtWith;
		}
	}

	if (b == AFFECT_ENTIRE) {
		if (on) {
			display->cancelPopup();
		}
		if (on && isShiftButtonPressed() && isButtonPressed(LEARN)) {
			if (runtimeFeatureSettings.get(RuntimeFeatureSettingType::EmulatedDisplay)
			    != RuntimeFeatureStateEmulatedDisplay::Hardware) {
				deluge::hid::display::swapDisplayType();
				goto dealtWith;
			}
		}
	}
	else if (b == BACK) [[unlikely]] {
		if (on) {
			uiTimerManager.setTimer(TimerName::BACK_MENU_EXIT, LONG_PRESS_DURATION);
		}
		else {
			uiTimerManager.unsetTimer(TimerName::BACK_MENU_EXIT);
		}
	}
	else if (b == CROSS_SCREEN_EDIT) {
		if (on) {
			// The next release has a chance of toggling cross screen mode
			considerCrossScreenReleaseForCrossScreenMode = true;
		}
	}
	else if (b == SELECT_ENC) {
		if (on) {
			selectButtonPressUsedUp = false;
		}
	}

	result = getCurrentUI()->buttonAction(b, on, inCardRoutine);

	if (result == ActionResult::REMIND_ME_OUTSIDE_CARD_ROUTINE) {
		return ActionResult::REMIND_ME_OUTSIDE_CARD_ROUTINE;
	}
	else if (result == ActionResult::DEALT_WITH) {
		goto dealtWith;
	}

	// Play button
	if (b == PLAY) {
		if (on) {

			if (audioRecorder.recordingSource > AudioInputChannel::NONE && isButtonPressed(RECORD)) {
				// Stop output-recording at end of loop
				if (!recordButtonPressUsedUp && playbackHandler.isEitherClockActive()) {
					currentPlaybackMode->stopOutputRecordingAtLoopEnd();
				}
			}

			else {

				// if (inCardRoutine) return ActionResult::REMIND_ME_OUTSIDE_CARD_ROUTINE;
				playbackHandler.playButtonPressed(kInternalButtonPressLatency);

				// Begin output-recording simultaneously with playback
				if (isButtonPressed(RECORD) && playbackHandler.playbackState && !recordButtonPressUsedUp) {
					audioRecorder.beginOutputRecording();
				}
			}

			recordButtonPressUsedUp = true;
		}
	}
	// Shift button
	else if (b == SHIFT) {
		commandToggleShift(on);
	}
	// Record button
	else if (b == RECORD) {
		// Press on
		if (on) {
			timeRecordButtonPressed = AudioEngine::audioSampleTimer;

			recordButtonPressUsedUp = false;

			if (audioRecorder.recordingSource == AudioInputChannel::NONE) {
				if (isShiftButtonPressed()) {
					audioRecorder.beginOutputRecording();
					recordButtonPressUsedUp = true;
				}
			}
		}

		// Press off
		else {
			if (display->hasPopupOfType(PopupType::THRESHOLD_RECORDING_MODE)) {
				display->cancelPopup();
			}
			else if (!recordButtonPressUsedUp
			         && (int32_t)(AudioEngine::audioSampleTimer - timeRecordButtonPressed) < kShortPressTime) {
				if (audioRecorder.isCurrentlyResampling()) {
					audioRecorder.endRecordingSoon(kInternalButtonPressLatency);
				}
				else {
					playbackHandler.recordButtonPressed();
				}
			}
		}
	}

	// Tempo encoder button
	else if (b == TEMPO_ENC) {
		if (on) {
			if (isShiftButtonPressed()) {
				playbackHandler.commandClearTempoAutomation();
			}
			else if (isButtonPressed(TAP_TEMPO)) {
				playbackHandler.commandDisplaySwingInterval();
			}
			else {
				UI* currentUI = getCurrentUI();
				bool isOLEDSessionView =
				    display->haveOLED() && (currentUI == &sessionView || currentUI == &arrangerView);
				// only display tempo pop-up if we're using 7SEG or we're not currently in Song / Arranger View
				if (!loadSongUI.isLoadingSong() && !isOLEDSessionView) {
					playbackHandler.commandDisplayTempo();
				}
			}
		}
	}

	// Mod encoder buttons
	else if (b == MOD_ENCODER_0) {
		getCurrentUI()->modEncoderButtonAction(0, on);
	}
	else if (b == MOD_ENCODER_1) {
		getCurrentUI()->modEncoderButtonAction(1, on);
	}
dealtWith:

	return ActionResult::DEALT_WITH;
}
} // namespace

void commandToggleShift(bool on) {
	if (on) {
		timeShiftButtonPressed = AudioEngine::audioSampleTimer;

		// Shift should always be active when the button is physically pressed.
		shiftCurrentlyPressed = true;
		// The next release has a chance of activating sticky keys
		considerShiftReleaseForSticky = true;
		// Shift has changed, make sure we notify.
		shiftHasChangedSinceLastCheck = true;
	}
	else {
		uint32_t releaseTime = AudioEngine::audioSampleTimer;
		if (runtimeFeatureSettings.get(RuntimeFeatureSettingType::ShiftIsSticky) == RuntimeFeatureStateToggle::On) {
			uint32_t delta = releaseTime - timeShiftButtonPressed;
			if (delta > std::numeric_limits<uint32_t>::max() / 2) {
				// the audio sample timer has overflowed, the actual delta is time from the button down being
				// recorded -> overflow point + 0 -> current time.
				//
				// This logic technically breaks if the counter overflows more than once between shift down and up
				// but that would require the user to hold down shift for 2**32 / 44100 = 97391 seconds or about
				// 1.13 days. I think it's OK if we don't handle that.
				delta = std::numeric_limits<uint32_t>::max() - timeShiftButtonPressed;
				delta += releaseTime;
			}
			// We got a short press, maybe enable sticky keys
			// 5th of a second
			if (delta < FlashStorage::holdTime) {
				// unstick shift if another button was pressed while shift was held, or we were already stuck and
				// this short press is to get us unstuck.
				shiftCurrentlyStuck = considerShiftReleaseForSticky && !shiftCurrentlyStuck;
			}
		}

		// As long as shift isn't currently stuck (i.e. we just had a short press that enabled sticky keys), clear
		// the shift pressed flag on release.
		if (!shiftCurrentlyStuck) {
			shiftCurrentlyPressed = false;
			shiftHasChangedSinceLastCheck = true;
		}
	}
}

bool isButtonPressed(deluge::hid::Button b) {
	auto xy = deluge::hid::button::toXY(b);
	return buttonStates[xy.x][xy.y];
}

void noteDJTempoEncoderRotation() {
	if (djTempoEncoderButtonPending) {
		djTempoEncoderButtonTurned = true;
	}
}

bool isAnyOfButtonsPressed(std::initializer_list<deluge::hid::Button> buttons) {
	for (const auto button : buttons) {
		if (isButtonPressed(button)) {
			return true;
		}
	}
	return false;
}

bool isShiftButtonPressed() {
	return shiftCurrentlyPressed;
}

bool isShiftStuck() {
	return shiftCurrentlyStuck;
}

void clearShiftSticky() {
	shiftCurrentlyStuck = false;
	shiftCurrentlyPressed = false;
	shiftHasChangedSinceLastCheck = true;
}

bool shiftHasChanged() {
	bool toReturn = shiftHasChangedSinceLastCheck;
	shiftHasChangedSinceLastCheck = false;
	return toReturn;
}

// Correct any misunderstandings
void noPressesHappening(bool inCardRoutine) {
	for (int32_t x = 0; x < NUM_BUTTON_COLS; x++) {
		for (int32_t y = 0; y < NUM_BUTTON_ROWS; y++) {
			if (buttonStates[x][y]) {
				buttonAction(deluge::hid::button::fromXY(x, y), false, inCardRoutine);
			}
		}
		flushPendingChordEvents(inCardRoutine);
	}
}
void ignoreCurrentShiftForSticky() {
	considerShiftReleaseForSticky = false;
}

const char* getButtonName(uint8_t button) {
	switch (button) {
	case deluge::hid::button::KnownButtons::AFFECT_ENTIRE:
		return "AFFECT_ENTIRE";
	case deluge::hid::button::KnownButtons::SESSION_VIEW:
		return "SESSION_VIEW";
	case deluge::hid::button::KnownButtons::CLIP_VIEW:
		return "CLIP_VIEW";
	case deluge::hid::button::KnownButtons::SYNTH:
		return "SYNTH";
	case deluge::hid::button::KnownButtons::KIT:
		return "KIT";
	case deluge::hid::button::KnownButtons::MIDI:
		return "MIDI";
	case deluge::hid::button::KnownButtons::CV:
		return "CV";
	case deluge::hid::button::KnownButtons::KEYBOARD:
		return "KEYBOARD";
	case deluge::hid::button::KnownButtons::SCALE_MODE:
		return "SCALE_MODE";
	case deluge::hid::button::KnownButtons::CROSS_SCREEN_EDIT:
		return "CROSS_SCREEN_EDIT";
	case deluge::hid::button::KnownButtons::BACK:
		return "BACK";
	case deluge::hid::button::KnownButtons::LOAD:
		return "LOAD";
	case deluge::hid::button::KnownButtons::SAVE:
		return "SAVE";
	case deluge::hid::button::KnownButtons::LEARN:
		return "LEARN";
	case deluge::hid::button::KnownButtons::TAP_TEMPO:
		return "TAP_TEMPO";
	case deluge::hid::button::KnownButtons::SYNC_SCALING:
		return "SYNC_SCALING";
	case deluge::hid::button::KnownButtons::TRIPLETS:
		return "TRIPLETS";
	case deluge::hid::button::KnownButtons::PLAY:
		return "PLAY";
	case deluge::hid::button::KnownButtons::RECORD:
		return "RECORD";
	case deluge::hid::button::KnownButtons::SHIFT:
		return "SHIFT";
	case deluge::hid::button::KnownButtons::MOD7:
		return "MOD7";
	case deluge::hid::button::KnownButtons::X_ENC:
		return "X_ENC";
	case deluge::hid::button::KnownButtons::Y_ENC:
		return "Y_ENC";
	case deluge::hid::button::KnownButtons::MOD_ENCODER_0:
		return "MOD_ENCODER_0";
	case deluge::hid::button::KnownButtons::MOD_ENCODER_1:
		return "MOD_ENCODER_1";
	case deluge::hid::button::KnownButtons::SELECT_ENC:
		return "SELECT_ENC";
	case deluge::hid::button::KnownButtons::TEMPO_ENC:
		return "TEMPO_ENC";
	default:
		return "UNKNOWN_BUTTON";
	}
}

} // namespace Buttons

/*
 * Copyright © 2026 Synthstrom Audible Limited
 *
 * This file is part of The Synthstrom Audible Deluge Firmware.
 *
 * The Synthstrom Audible Deluge Firmware is free software: you can redistribute it and/or modify it under the
 * terms of the GNU General Public License as published by the Free Software Foundation, either version 3 of the
 * License, or (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY;
 * without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License along with this program.
 * If not, see <https://www.gnu.org/licenses/>.
 */

#include "beat_detector_diagnostic.h"

#include "beat_detector.h"
#include "dj_mode.h"
#include "hid/display/display.h"
#include "hid/display/oled.h"
#include "printf.h"
#include <algorithm>

namespace deluge::dj_mode::beat_detector_diagnostic {
namespace {

constexpr uint8_t kParameterChangeOverlayTicks = 20;
bool active = false;
bool sevenSegmentPageDrawn = false;
uint8_t sevenSegmentTicks = 0;
uint8_t sevenSegmentPage = 0;
uint8_t selectedParameter = 0;
uint8_t changedParameter = 0;
uint8_t changedParameterValue = 0;
uint8_t parameterChangeOverlayTicks = 0;
beat_detector::Status lastSevenSegmentStatus = beat_detector::Status::Error;

const char* parameterLabel(uint8_t parameter) {
	switch (parameter) {
	case 0:
		return "RET CONF";
	case 1:
		return "UNLOCK";
	case 2:
		return "LOCK CONF";
	default:
		return "STABILITY";
	}
}

uint8_t parameterValue(uint8_t parameter, const beat_detector::TuningParameters& tuning) {
	switch (parameter) {
	case 0:
		return tuning.retainedConfidenceThreshold;
	case 1:
		return tuning.unlockConfirmations;
	case 2:
		return tuning.lockConfidenceThreshold;
	default:
		return tuning.lockStabilityScans;
	}
}

uint8_t adjustValue(uint8_t value, int32_t offset, uint8_t minimum, uint8_t maximum) {
	const int64_t adjusted = static_cast<int64_t>(value) + offset;
	return static_cast<uint8_t>(std::clamp<int64_t>(adjusted, minimum, maximum));
}

const char* statusText(beat_detector::Status status) {
	switch (status) {
	case beat_detector::Status::NoInput:
		return "NO INPUT";
	case beat_detector::Status::Searching:
		return "SEARCHING";
	case beat_detector::Status::Locked:
		return "LOCKED";
	case beat_detector::Status::Error:
	default:
		return "FFT ERROR";
	}
}

void updateOled(const beat_detector::Snapshot& snapshot) {
	char detectedBpm[16];
	if (snapshot.status == beat_detector::Status::Locked) {
		snprintf_(detectedBpm, sizeof(detectedBpm), "DET: %u.%u", static_cast<unsigned>(snapshot.bpmTenths / 10),
		          static_cast<unsigned>(snapshot.bpmTenths % 10));
	}
	else {
		snprintf_(detectedBpm, sizeof(detectedBpm), "DET: --.-");
	}

	char appliedBpm[16];
	if (snapshot.hasAppliedBpm) {
		snprintf_(appliedBpm, sizeof(appliedBpm), "APP: %u.%u",
		          static_cast<unsigned>(snapshot.appliedBpmTenths / 10),
		          static_cast<unsigned>(snapshot.appliedBpmTenths % 10));
	}
	else {
		snprintf_(appliedBpm, sizeof(appliedBpm), "APP: --.-");
	}

	char confidence[20];
	snprintf_(confidence, sizeof(confidence), "CONF: %u%%", static_cast<unsigned>(snapshot.confidence));

	const uint8_t phasePercent =
	    snapshot.status == beat_detector::Status::Locked ? snapshot.phasePercent : 0;
	const auto tuning = beat_detector::getTuningParameters();
	char parameter[24];
	const uint8_t parameterIndex = parameterChangeOverlayTicks > 0 ? changedParameter : selectedParameter;
	const uint8_t value =
	    parameterChangeOverlayTicks > 0 ? changedParameterValue : parameterValue(parameterIndex, tuning);
	if (parameterChangeOverlayTicks > 0) {
		snprintf_(parameter, sizeof(parameter), "SET %s: %u", parameterLabel(parameterIndex),
		          static_cast<unsigned>(value));
	}
	else {
		snprintf_(parameter, sizeof(parameter), ">%s: %u", parameterLabel(parameterIndex), static_cast<unsigned>(value));
	}
	hid::display::OLED::showBeatDetectorDiagnostic(statusText(snapshot.status), detectedBpm, appliedBpm, confidence,
	                                               phasePercent, parameter, parameterChangeOverlayTicks > 0);
}

void updateSevenSegment(const beat_detector::Snapshot& snapshot) {
	const bool showingParameterChange = parameterChangeOverlayTicks > 0;
	if (showingParameterChange) {
		sevenSegmentPage = 5;
		sevenSegmentTicks = 0;
		sevenSegmentPageDrawn = true;
	}
	else if (snapshot.status != lastSevenSegmentStatus) {
		lastSevenSegmentStatus = snapshot.status;
		sevenSegmentPage = 0;
		sevenSegmentTicks = 0;
	}
	else if (sevenSegmentPageDrawn && ++sevenSegmentTicks < 8) {
		return;
	}
	sevenSegmentTicks = 0;
	sevenSegmentPageDrawn = true;

	char text[8];
	switch (sevenSegmentPage) {
	case 0:
		switch (snapshot.status) {
		case beat_detector::Status::NoInput:
			snprintf_(text, sizeof(text), "NOIN");
			break;
		case beat_detector::Status::Searching:
			snprintf_(text, sizeof(text), "SEAr");
			break;
		case beat_detector::Status::Locked:
			snprintf_(text, sizeof(text), "LOCK");
			break;
		case beat_detector::Status::Error:
		default:
			snprintf_(text, sizeof(text), "FAIL");
			break;
		}
		break;
	case 1:
		if (snapshot.status == beat_detector::Status::Locked) {
			const uint32_t bpm = std::min<uint32_t>(999, (snapshot.bpmTenths + 5) / 10);
			snprintf_(text, sizeof(text), "d%03u", bpm);
		}
		else {
			snprintf_(text, sizeof(text), "d---");
		}
		break;
	case 2:
		if (snapshot.hasAppliedBpm) {
			const uint32_t bpm = std::min<uint32_t>(999, (snapshot.appliedBpmTenths + 5) / 10);
			snprintf_(text, sizeof(text), "a%03u", bpm);
		}
		else {
			snprintf_(text, sizeof(text), "a---");
		}
		break;
	case 3:
		snprintf_(text, sizeof(text), "C%03u", static_cast<unsigned>(snapshot.confidence));
		break;
	case 4:
		if (snapshot.status == beat_detector::Status::Locked) {
			snprintf_(text, sizeof(text), "P%03u", static_cast<unsigned>(snapshot.phasePercent));
		}
		else {
			snprintf_(text, sizeof(text), "P---");
		}
		break;
	default: {
		const auto tuning = beat_detector::getTuningParameters();
		const uint8_t parameterIndex = showingParameterChange ? changedParameter : selectedParameter;
		const uint8_t value = showingParameterChange ? changedParameterValue : parameterValue(parameterIndex, tuning);
		char parameterPrefix;
		switch (parameterIndex) {
		case 0:
			parameterPrefix = 'r';
			break;
		case 1:
			parameterPrefix = 'u';
			break;
		case 2:
			parameterPrefix = 'c';
			break;
		default:
			parameterPrefix = 's';
			break;
		}
		snprintf_(text, sizeof(text), "%c%03u", parameterPrefix, static_cast<unsigned>(value));
		break;
	}
	}

	display->displayPopup(text, 0, false, 255, 1, PopupType::NOTIFICATION);
	if (!showingParameterChange) {
		sevenSegmentPage = (sevenSegmentPage + 1) % 6;
	}
}

} // namespace

void start() {
	if (!deluge::dj_mode::isEnabled()) {
		return;
	}
	beat_detector::resetTuningParameters();
	selectedParameter = 0;
	parameterChangeOverlayTicks = 0;
	active = true;
	sevenSegmentPageDrawn = false;
	sevenSegmentTicks = 0;
	routine();
}

void stop() {
	if (!active) {
		return;
	}
	active = false;
	beat_detector::resetTuningParameters();
	parameterChangeOverlayTicks = 0;
	if (display->haveOLED()) {
		hid::display::OLED::dismissBeatDetectorDiagnostic();
	}
	else {
		display->cancelPopup();
	}
}

void toggle() {
	if (active) {
		stop();
	}
	else {
		start();
	}
}

bool isActive() {
	return active && deluge::dj_mode::isEnabled();
}

void horizontalEncoderAction(int32_t offset) {
	if (!isActive() || offset == 0) {
		return;
	}
	const int32_t parameterDelta = offset % 4;
	selectedParameter = static_cast<uint8_t>((selectedParameter + parameterDelta + 4) % 4);
	parameterChangeOverlayTicks = 0;
	sevenSegmentPage = 5;
	sevenSegmentTicks = 7;
	routine();
}

void verticalEncoderAction(int32_t offset) {
	if (!isActive() || offset == 0) {
		return;
	}

	auto tuning = beat_detector::getTuningParameters();
	const uint8_t previousValue = parameterValue(selectedParameter, tuning);
	if (selectedParameter == 0) {
		tuning.retainedConfidenceThreshold =
		    adjustValue(tuning.retainedConfidenceThreshold, offset, 20, 40);
	}
	else if (selectedParameter == 1) {
		tuning.unlockConfirmations = adjustValue(tuning.unlockConfirmations, offset, 8, 16);
	}
	else if (selectedParameter == 2) {
		tuning.lockConfidenceThreshold = adjustValue(tuning.lockConfidenceThreshold, offset, 40, 65);
	}
	else {
		tuning.lockStabilityScans = adjustValue(tuning.lockStabilityScans, offset, 3, 8);
	}
	beat_detector::setTuningParameters(tuning);
	const uint8_t updatedValue = parameterValue(selectedParameter, tuning);
	if (updatedValue != previousValue) {
		changedParameter = selectedParameter;
		changedParameterValue = updatedValue;
		parameterChangeOverlayTicks = kParameterChangeOverlayTicks;
	}
	sevenSegmentPage = 5;
	sevenSegmentTicks = 7;
	routine();
}

void routine() {
	if (!active) {
		return;
	}
	if (!deluge::dj_mode::isEnabled()) {
		stop();
		return;
	}

	const auto snapshot = beat_detector::getSnapshot();
	if (display->haveOLED()) {
		updateOled(snapshot);
	}
	else {
		updateSevenSegment(snapshot);
	}
	if (parameterChangeOverlayTicks > 0) {
		--parameterChangeOverlayTicks;
		if (parameterChangeOverlayTicks == 0 && !display->haveOLED()) {
			sevenSegmentPage = 0;
			sevenSegmentTicks = 0;
			sevenSegmentPageDrawn = false;
		}
	}
}

} // namespace deluge::dj_mode::beat_detector_diagnostic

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
#include "model/settings/runtime_feature_settings.h"
#include "printf.h"
#include <algorithm>

namespace deluge::dj_mode::beat_detector_diagnostic {
namespace {

bool active = false;
bool sevenSegmentPageDrawn = false;
uint8_t sevenSegmentTicks = 0;
uint8_t sevenSegmentPage = 0;
beat_detector::Status lastSevenSegmentStatus = beat_detector::Status::Error;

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

const char* rangeText(uint32_t range) {
	switch (static_cast<RuntimeFeatureStateBeatRange>(range)) {
	case RuntimeFeatureStateBeatRange::Low:
		return "LOW";
	case RuntimeFeatureStateBeatRange::High:
		return "HIGH";
	case RuntimeFeatureStateBeatRange::Mid:
	default:
		return "MID";
	}
}

char rangeCode(uint32_t range) {
	switch (static_cast<RuntimeFeatureStateBeatRange>(range)) {
	case RuntimeFeatureStateBeatRange::Low:
		return 'L';
	case RuntimeFeatureStateBeatRange::High:
		return 'H';
	case RuntimeFeatureStateBeatRange::Mid:
	default:
		return 'M';
	}
}

void updateOled(const beat_detector::Snapshot& snapshot) {
	char bpm[12];
	if (snapshot.status == beat_detector::Status::Locked) {
		snprintf_(bpm, sizeof(bpm), "BPM: %u.%u", static_cast<unsigned>(snapshot.bpmTenths / 10),
		          static_cast<unsigned>(snapshot.bpmTenths % 10));
	}
	else {
		snprintf_(bpm, sizeof(bpm), "BPM: --.-");
	}

	char confidence[20];
	snprintf_(confidence, sizeof(confidence), "CONFIDENCE: %u%%", static_cast<unsigned>(snapshot.confidence));

	char phase[16];
	if (snapshot.status == beat_detector::Status::Locked) {
		snprintf_(phase, sizeof(phase), "PHASE: %u%%", static_cast<unsigned>(snapshot.phasePercent));
	}
	else {
		snprintf_(phase, sizeof(phase), "PHASE: --%%");
	}

	char range[16];
	snprintf_(range, sizeof(range), "RANGE: %s", rangeText(snapshot.beatRange));
	hid::display::OLED::showBeatDetectorDiagnostic(statusText(snapshot.status), bpm, confidence, phase, range);
}

void updateSevenSegment(const beat_detector::Snapshot& snapshot) {
	if (snapshot.status != lastSevenSegmentStatus) {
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
		snprintf_(text, sizeof(text), "%s", rangeText(snapshot.beatRange));
		break;
	case 2:
		if (snapshot.status == beat_detector::Status::Locked) {
			const uint32_t bpm = std::min<uint32_t>(999, (snapshot.bpmTenths + 5) / 10);
			snprintf_(text, sizeof(text), "%c%03u", rangeCode(snapshot.beatRange), bpm);
		}
		else {
			snprintf_(text, sizeof(text), "----");
		}
		break;
	case 3:
		snprintf_(text, sizeof(text), "C%03u", static_cast<unsigned>(snapshot.confidence));
		break;
	default:
		if (snapshot.status == beat_detector::Status::Locked) {
			snprintf_(text, sizeof(text), "P%03u", static_cast<unsigned>(snapshot.phasePercent));
		}
		else {
			snprintf_(text, sizeof(text), "P---");
		}
		break;
	}

	display->displayPopup(text, 0, false, 255, 1, PopupType::NOTIFICATION);
	sevenSegmentPage = (sevenSegmentPage + 1) % 5;
}

} // namespace

void start() {
	if (!deluge::dj_mode::isEnabled()) {
		return;
	}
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
	return active;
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
}

} // namespace deluge::dj_mode::beat_detector_diagnostic

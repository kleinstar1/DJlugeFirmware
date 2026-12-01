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
#include "OSLikeStuff/scheduler_api.h"
#include "hid/display/display.h"
#include "hid/display/oled.h"
#include "printf.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>

namespace deluge::dj_mode::beat_detector_diagnostic {
namespace {

constexpr uint8_t kParameterChangeOverlayTicks = 20;
std::atomic<bool> active{false};
bool sevenSegmentPageDrawn = false;
uint8_t sevenSegmentTicks = 0;
uint8_t sevenSegmentPage = 0;
uint8_t selectedParameter = 0;
uint8_t changedParameter = 0;
uint8_t changedParameterValue = 0;
uint8_t parameterChangeOverlayTicks = 0;
double parameterChangeDisplayExpiresAt = 0.0;
beat_detector::Status lastSevenSegmentStatus = beat_detector::Status::Error;
std::atomic<bool> captureEncoderEdges{false};
std::array<std::atomic<int32_t>, 6> rawEncoderEdges{};
std::array<std::atomic<int32_t>, 6> lastRawMovement{};
std::array<std::atomic<uint32_t>, 6> encoderIrqCounts{};
std::atomic<int32_t> horizontalPending{0};
std::atomic<int32_t> horizontalTaken{0};
std::atomic<int32_t> verticalPending{0};
std::atomic<int32_t> verticalTaken{0};
std::atomic<int32_t> tempoPending{0};
std::atomic<int32_t> tempoTaken{0};
std::atomic<int32_t> upperGoldPending{0};
std::atomic<int32_t> upperGoldEdgesTaken{0};
std::atomic<int32_t> upperGoldDetents{0};
std::atomic<int32_t> lowerGoldPending{0};
std::atomic<int32_t> lowerGoldEdgesTaken{0};
std::atomic<int32_t> lowerGoldDetents{0};
std::atomic<uint32_t> horizontalHandlerCalls{0};
std::atomic<uint32_t> verticalHandlerCalls{0};
std::atomic<uint8_t> selectedBefore{0};
std::atomic<uint8_t> selectedAfter{0};
std::atomic<uint8_t> parameterBefore{0};
std::atomic<uint8_t> parameterAfter{0};
std::atomic<uint8_t> scanRetainedConfidence{0};
std::atomic<uint8_t> scanUnlockConfirmations{0};
std::atomic<uint8_t> scanLockConfidence{0};
std::atomic<uint8_t> scanLockStability{0};
std::atomic<uint32_t> detectorScanCount{0};
std::atomic<bool> tempoButtonPressed{false};
std::atomic<bool> shiftPressed{false};
std::atomic<bool> tabPressed{false};
std::atomic<TempoControlPath> tempoControlPath{TempoControlPath::None};
std::atomic<uint32_t> tempoHandlerCalls{0};
std::atomic<int32_t> tempoBpmBeforeTenths{0};
std::atomic<int32_t> tempoBpmAfterTenths{0};

enum class LastActivity : uint8_t { None, Horizontal, Vertical, Tempo };
std::atomic<LastActivity> lastActivity{LastActivity::None};
int32_t lastObservedHorizontalEdges = 0;
int32_t lastObservedVerticalEdges = 0;
int32_t lastObservedTempoEdges = 0;
uint32_t lastObservedHorizontalIrqs = 0;
uint32_t lastObservedVerticalIrqs = 0;
uint32_t lastObservedTempoIrqs = 0;
bool horizontalMovementObserved = false;
bool verticalMovementObserved = false;

int32_t bpmToTenths(float bpm) {
	return static_cast<int32_t>(std::lround(bpm * 10.0f));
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

const char* parameterName(uint8_t parameter) {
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

uint8_t adjustValue(uint8_t value, int32_t offset, uint8_t minimum, uint8_t maximum) {
	const int64_t adjusted = static_cast<int64_t>(value) + offset;
	return static_cast<uint8_t>(std::clamp<int64_t>(adjusted, minimum, maximum));
}

const char* statusText(beat_detector::Status status) {
	switch (status) {
	case beat_detector::Status::NoInput:
		return "NO INPUT";
	case beat_detector::Status::Searching:
		return "SEARCH";
	case beat_detector::Status::Locked:
		return "LOCKED";
	case beat_detector::Status::Error:
	default:
		return "FFT ERR";
	}
}

void updateOled(const beat_detector::Snapshot& snapshot) {
	char lines[8][32]{};
	const bool locked = snapshot.status == beat_detector::Status::Locked;
	char phase[8];
	if (locked) {
		snprintf_(phase, sizeof(phase), "P%u%%", static_cast<unsigned>(snapshot.phasePercent));
	}
	else {
		snprintf_(phase, sizeof(phase), "P--");
	}
	snprintf_(lines[0], sizeof(lines[0]), "%s C%u%% %s", statusText(snapshot.status),
	          static_cast<unsigned>(snapshot.confidence), phase);
	char detectedBpm[8];
	if (locked) {
		snprintf_(detectedBpm, sizeof(detectedBpm), "%u.%u", static_cast<unsigned>(snapshot.bpmTenths / 10),
		          static_cast<unsigned>(snapshot.bpmTenths % 10));
	}
	else {
		snprintf_(detectedBpm, sizeof(detectedBpm), "--.-");
	}
	char delugeBpm[8];
	if (snapshot.hasAppliedBpm) {
		snprintf_(delugeBpm, sizeof(delugeBpm), "%u.%u", static_cast<unsigned>(snapshot.appliedBpmTenths / 10),
		          static_cast<unsigned>(snapshot.appliedBpmTenths % 10));
	}
	else {
		snprintf_(delugeBpm, sizeof(delugeBpm), "--.-");
	}
	snprintf_(lines[1], sizeof(lines[1]), "A:%s Del:%s", detectedBpm, delugeBpm);
	const auto range = beat_detector::getTempoRangeBounds(snapshot.beatRange);
	snprintf_(lines[2], sizeof(lines[2]), "AUTO BPM %s %u-%u",
	          snapshot.automaticBpmApplicationEnabled ? "ON" : "OFF",
	          static_cast<unsigned>(range.minimumBpm), static_cast<unsigned>(range.maximumBpm));
	if (getSystemTime() < parameterChangeDisplayExpiresAt) {
		snprintf_(lines[7], sizeof(lines[7]), "SET %s %u", parameterName(changedParameter),
		          static_cast<unsigned>(changedParameterValue));
	}
	const char* linePointers[8];
	for (uint8_t line = 0; line < 8; ++line) {
		linePointers[line] = lines[line];
	}
	hid::display::OLED::showBeatDetectorDiagnostic(linePointers, 8, locked ? snapshot.phasePercent : 0);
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

void recordQuadratureMovement(uint8_t encoderIndex, int8_t movement) {
	if (encoderIndex < rawEncoderEdges.size() && captureEncoderEdges.load(std::memory_order_relaxed)) {
		if (movement != 0) {
			rawEncoderEdges[encoderIndex].fetch_add(movement, std::memory_order_relaxed);
			lastRawMovement[encoderIndex].store(movement, std::memory_order_relaxed);
		}
	}
}

void recordEncoderIrqMovement(uint8_t encoderIndex, int8_t movement) {
	if (encoderIndex < lastRawMovement.size() && captureEncoderEdges.load(std::memory_order_relaxed)) {
		lastRawMovement[encoderIndex].store(movement, std::memory_order_relaxed);
		encoderIrqCounts[encoderIndex].fetch_add(1, std::memory_order_relaxed);
	}
}

void recordEncoderQueueSnapshot(int32_t horizontalDelta, int32_t verticalDelta, int32_t tempoDelta,
                                int32_t upperDelta, int32_t lowerDelta) {
	if (!captureEncoderEdges.load(std::memory_order_relaxed)) {
		return;
	}
	const int32_t horizontalEdges = rawEncoderEdges[1].load(std::memory_order_relaxed);
	const int32_t verticalEdges = rawEncoderEdges[0].load(std::memory_order_relaxed);
	const int32_t tempoEdges = rawEncoderEdges[2].load(std::memory_order_relaxed);
	const uint32_t horizontalIrqs = encoderIrqCounts[1].load(std::memory_order_relaxed);
	const uint32_t verticalIrqs = encoderIrqCounts[0].load(std::memory_order_relaxed);
	const uint32_t tempoIrqs = encoderIrqCounts[2].load(std::memory_order_relaxed);
	const bool horizontalEvent = horizontalEdges != lastObservedHorizontalEdges
	                             || horizontalIrqs != lastObservedHorizontalIrqs;
	const bool verticalEvent = verticalEdges != lastObservedVerticalEdges
	                           || verticalIrqs != lastObservedVerticalIrqs;
	const bool tempoEvent = tempoEdges != lastObservedTempoEdges || tempoIrqs != lastObservedTempoIrqs;
	if (horizontalDelta != 0 || horizontalEvent) {
		horizontalPending.store(horizontalDelta, std::memory_order_relaxed);
		horizontalMovementObserved = horizontalEvent;
	}
	if (verticalDelta != 0 || verticalEvent) {
		verticalPending.store(verticalDelta, std::memory_order_relaxed);
		verticalMovementObserved = verticalEvent;
	}
	if (tempoDelta != 0 || tempoEvent) {
		tempoPending.store(tempoDelta, std::memory_order_relaxed);
		if (tempoEvent && tempoDelta == 0) {
			tempoTaken.store(0, std::memory_order_relaxed);
		}
	}
	lastObservedHorizontalEdges = horizontalEdges;
	lastObservedVerticalEdges = verticalEdges;
	lastObservedTempoEdges = tempoEdges;
	lastObservedHorizontalIrqs = horizontalIrqs;
	lastObservedVerticalIrqs = verticalIrqs;
	lastObservedTempoIrqs = tempoIrqs;
	if (upperDelta != 0) {
		upperGoldPending.store(upperDelta, std::memory_order_relaxed);
	}
	if (lowerDelta != 0) {
		lowerGoldPending.store(lowerDelta, std::memory_order_relaxed);
	}
}

void recordDiagnosticEncoderDispatch(int32_t horizontalDelta, int32_t verticalDelta, int32_t upperEdges,
                                     int32_t upperDetents, int32_t lowerEdges, int32_t lowerDetents) {
	if (!captureEncoderEdges.load(std::memory_order_relaxed)) {
		return;
	}
	if (horizontalDelta != 0 || horizontalMovementObserved) {
		horizontalTaken.store(horizontalDelta, std::memory_order_relaxed);
		horizontalMovementObserved = false;
	}
	if (verticalDelta != 0 || verticalMovementObserved) {
		verticalTaken.store(verticalDelta, std::memory_order_relaxed);
		verticalMovementObserved = false;
	}
	if (upperEdges != 0) {
		upperGoldEdgesTaken.store(upperEdges, std::memory_order_relaxed);
		upperGoldDetents.store(upperDetents, std::memory_order_relaxed);
	}
	if (lowerEdges != 0) {
		lowerGoldEdgesTaken.store(lowerEdges, std::memory_order_relaxed);
		lowerGoldDetents.store(lowerDetents, std::memory_order_relaxed);
	}
}

void recordTempoEncoderInput(int32_t pending, int32_t taken, bool buttonPressed, bool shift, bool tab) {
	if (!captureEncoderEdges.load(std::memory_order_relaxed)) {
		return;
	}
	if (pending != 0) {
		tempoPending.store(pending, std::memory_order_relaxed);
	}
	if (taken != 0) {
		tempoTaken.store(taken, std::memory_order_relaxed);
		tempoButtonPressed.store(buttonPressed, std::memory_order_relaxed);
		shiftPressed.store(shift, std::memory_order_relaxed);
		tabPressed.store(tab, std::memory_order_relaxed);
		lastActivity.store(LastActivity::Tempo, std::memory_order_relaxed);
	}
}

void recordTempoButtonEvent(bool buttonPressed, bool shift, bool tab) {
	if (!captureEncoderEdges.load(std::memory_order_relaxed) || !buttonPressed) {
		return;
	}
	tempoButtonPressed.store(buttonPressed, std::memory_order_relaxed);
	shiftPressed.store(shift, std::memory_order_relaxed);
	tabPressed.store(tab, std::memory_order_relaxed);
	lastActivity.store(LastActivity::Tempo, std::memory_order_relaxed);
}

void recordTempoDispatchTarget(TempoControlPath path) {
	if (!captureEncoderEdges.load(std::memory_order_relaxed)) {
		return;
	}
	tempoControlPath.store(path, std::memory_order_relaxed);
	lastActivity.store(LastActivity::Tempo, std::memory_order_relaxed);
}

void recordTempoOutcome(TempoControlPath path, float bpmBefore, float bpmAfter) {
	if (!captureEncoderEdges.load(std::memory_order_relaxed)) {
		return;
	}
	tempoControlPath.store(path, std::memory_order_relaxed);
	tempoBpmBeforeTenths.store(bpmToTenths(bpmBefore), std::memory_order_relaxed);
	tempoBpmAfterTenths.store(bpmToTenths(bpmAfter), std::memory_order_relaxed);
	tempoHandlerCalls.fetch_add(1, std::memory_order_relaxed);
	lastActivity.store(LastActivity::Tempo, std::memory_order_relaxed);
}

void recordTempoActualBpm(float bpmAfter) {
	if (captureEncoderEdges.load(std::memory_order_relaxed)) {
		tempoBpmAfterTenths.store(bpmToTenths(bpmAfter), std::memory_order_relaxed);
	}
}

void recordDetectorScanTuning(const beat_detector::TuningParameters& tuning) {
	if (!captureEncoderEdges.load(std::memory_order_relaxed)) {
		return;
	}
	scanRetainedConfidence.store(tuning.retainedConfidenceThreshold, std::memory_order_relaxed);
	scanUnlockConfirmations.store(tuning.unlockConfirmations, std::memory_order_relaxed);
	scanLockConfidence.store(tuning.lockConfidenceThreshold, std::memory_order_relaxed);
	scanLockStability.store(tuning.lockStabilityScans, std::memory_order_relaxed);
	detectorScanCount.fetch_add(1, std::memory_order_relaxed);
}

RuntimeTelemetry getRuntimeTelemetry() {
	RuntimeTelemetry telemetry;
	telemetry.diagnosticActive = isActive();
	telemetry.horizontalPending = horizontalPending.load(std::memory_order_relaxed);
	telemetry.horizontalTaken = horizontalTaken.load(std::memory_order_relaxed);
	telemetry.verticalPending = verticalPending.load(std::memory_order_relaxed);
	telemetry.verticalTaken = verticalTaken.load(std::memory_order_relaxed);
	telemetry.tempoPending = tempoPending.load(std::memory_order_relaxed);
	telemetry.tempoTaken = tempoTaken.load(std::memory_order_relaxed);
	telemetry.upperGoldPending = upperGoldPending.load(std::memory_order_relaxed);
	telemetry.upperGoldEdgesTaken = upperGoldEdgesTaken.load(std::memory_order_relaxed);
	telemetry.upperGoldDetents = upperGoldDetents.load(std::memory_order_relaxed);
	telemetry.lowerGoldPending = lowerGoldPending.load(std::memory_order_relaxed);
	telemetry.lowerGoldEdgesTaken = lowerGoldEdgesTaken.load(std::memory_order_relaxed);
	telemetry.lowerGoldDetents = lowerGoldDetents.load(std::memory_order_relaxed);
	telemetry.horizontalRawEdges = lastRawMovement[1].load(std::memory_order_relaxed);
	telemetry.verticalRawEdges = lastRawMovement[0].load(std::memory_order_relaxed);
	telemetry.tempoRawEdges = lastRawMovement[2].load(std::memory_order_relaxed);
	telemetry.horizontalIrqCount = encoderIrqCounts[1].load(std::memory_order_relaxed);
	telemetry.verticalIrqCount = encoderIrqCounts[0].load(std::memory_order_relaxed);
	telemetry.tempoIrqCount = encoderIrqCounts[2].load(std::memory_order_relaxed);
	telemetry.horizontalHandlerCalls = horizontalHandlerCalls.load(std::memory_order_relaxed);
	telemetry.verticalHandlerCalls = verticalHandlerCalls.load(std::memory_order_relaxed);
	telemetry.selectedBefore = selectedBefore.load(std::memory_order_relaxed);
	telemetry.selectedAfter = selectedAfter.load(std::memory_order_relaxed);
	telemetry.parameterBefore = parameterBefore.load(std::memory_order_relaxed);
	telemetry.parameterAfter = parameterAfter.load(std::memory_order_relaxed);
	telemetry.detectorScanTuning = {scanRetainedConfidence.load(std::memory_order_relaxed),
	                                scanUnlockConfirmations.load(std::memory_order_relaxed),
	                                scanLockConfidence.load(std::memory_order_relaxed),
	                                scanLockStability.load(std::memory_order_relaxed)};
	telemetry.detectorScanCount = detectorScanCount.load(std::memory_order_relaxed);
	telemetry.tempoButtonPressed = tempoButtonPressed.load(std::memory_order_relaxed);
	telemetry.shiftPressed = shiftPressed.load(std::memory_order_relaxed);
	telemetry.tabPressed = tabPressed.load(std::memory_order_relaxed);
	telemetry.tempoControlPath = tempoControlPath.load(std::memory_order_relaxed);
	telemetry.tempoHandlerCalls = tempoHandlerCalls.load(std::memory_order_relaxed);
	telemetry.tempoBpmBeforeTenths = tempoBpmBeforeTenths.load(std::memory_order_relaxed);
	telemetry.tempoBpmAfterTenths = tempoBpmAfterTenths.load(std::memory_order_relaxed);
	telemetry.lastActivity = static_cast<uint8_t>(lastActivity.load(std::memory_order_relaxed));
	return telemetry;
}

void start() {
	if (!deluge::dj_mode::isEnabled()) {
		return;
	}
	beat_detector::resetTuningParameters();
	captureEncoderEdges.store(false, std::memory_order_relaxed);
	for (auto& count : rawEncoderEdges) {
		count.store(0, std::memory_order_relaxed);
	}
	for (auto& movement : lastRawMovement) {
		movement.store(0, std::memory_order_relaxed);
	}
	for (auto& count : encoderIrqCounts) {
		count.store(0, std::memory_order_relaxed);
	}
	horizontalPending.store(0, std::memory_order_relaxed);
	horizontalTaken.store(0, std::memory_order_relaxed);
	verticalPending.store(0, std::memory_order_relaxed);
	verticalTaken.store(0, std::memory_order_relaxed);
	tempoPending.store(0, std::memory_order_relaxed);
	tempoTaken.store(0, std::memory_order_relaxed);
	upperGoldPending.store(0, std::memory_order_relaxed);
	upperGoldEdgesTaken.store(0, std::memory_order_relaxed);
	upperGoldDetents.store(0, std::memory_order_relaxed);
	lowerGoldPending.store(0, std::memory_order_relaxed);
	lowerGoldEdgesTaken.store(0, std::memory_order_relaxed);
	lowerGoldDetents.store(0, std::memory_order_relaxed);
	horizontalHandlerCalls.store(0, std::memory_order_relaxed);
	verticalHandlerCalls.store(0, std::memory_order_relaxed);
	selectedBefore.store(0, std::memory_order_relaxed);
	selectedAfter.store(0, std::memory_order_relaxed);
	parameterBefore.store(0, std::memory_order_relaxed);
	parameterAfter.store(0, std::memory_order_relaxed);
	scanRetainedConfidence.store(0, std::memory_order_relaxed);
	scanUnlockConfirmations.store(0, std::memory_order_relaxed);
	scanLockConfidence.store(0, std::memory_order_relaxed);
	scanLockStability.store(0, std::memory_order_relaxed);
	detectorScanCount.store(0, std::memory_order_relaxed);
	tempoHandlerCalls.store(0, std::memory_order_relaxed);
	tempoControlPath.store(TempoControlPath::None, std::memory_order_relaxed);
	tempoButtonPressed.store(false, std::memory_order_relaxed);
	shiftPressed.store(false, std::memory_order_relaxed);
	tabPressed.store(false, std::memory_order_relaxed);
	tempoBpmBeforeTenths.store(0, std::memory_order_relaxed);
	tempoBpmAfterTenths.store(0, std::memory_order_relaxed);
	lastActivity.store(LastActivity::None, std::memory_order_relaxed);
	lastObservedHorizontalEdges = 0;
	lastObservedVerticalEdges = 0;
	lastObservedTempoEdges = 0;
	lastObservedHorizontalIrqs = 0;
	lastObservedVerticalIrqs = 0;
	lastObservedTempoIrqs = 0;
	horizontalMovementObserved = false;
	verticalMovementObserved = false;
	selectedParameter = 0;
	parameterChangeOverlayTicks = 0;
	parameterChangeDisplayExpiresAt = 0.0;
	active.store(true, std::memory_order_release);
	captureEncoderEdges.store(true, std::memory_order_release);
	sevenSegmentPageDrawn = false;
	sevenSegmentTicks = 0;
	routine();
}

void stop() {
	if (!active.load(std::memory_order_acquire)) {
		return;
	}
	captureEncoderEdges.store(false, std::memory_order_release);
	active.store(false, std::memory_order_release);
	beat_detector::resetTuningParameters();
	parameterChangeOverlayTicks = 0;
	parameterChangeDisplayExpiresAt = 0.0;
	if (display->haveOLED()) {
		hid::display::OLED::dismissBeatDetectorDiagnostic();
	}
	else {
		display->cancelPopup();
	}
}

void toggle() {
	if (active.load(std::memory_order_acquire)) {
		stop();
	}
	else {
		start();
	}
}

bool isActive() {
	return active.load(std::memory_order_acquire) && deluge::dj_mode::isEnabled();
}

void horizontalEncoderAction(int32_t offset) {
	if (!isActive() || offset == 0) {
		return;
	}
	const uint8_t previousSelection = selectedParameter;
	const int32_t parameterDelta = offset % 4;
	selectedParameter = static_cast<uint8_t>((selectedParameter + parameterDelta + 4) % 4);
	selectedBefore.store(previousSelection, std::memory_order_relaxed);
	selectedAfter.store(selectedParameter, std::memory_order_relaxed);
	horizontalHandlerCalls.fetch_add(1, std::memory_order_relaxed);
	lastActivity.store(LastActivity::Horizontal, std::memory_order_relaxed);
	const auto tuning = beat_detector::getTuningParameters();
	changedParameter = selectedParameter;
	changedParameterValue = parameterValue(selectedParameter, tuning);
	parameterChangeDisplayExpiresAt = getSystemTime() + 1.0;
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
	const uint8_t oldValue = parameterValue(selectedParameter, tuning);
	selectedBefore.store(selectedParameter, std::memory_order_relaxed);
	selectedAfter.store(selectedParameter, std::memory_order_relaxed);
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
	parameterBefore.store(oldValue, std::memory_order_relaxed);
	parameterAfter.store(updatedValue, std::memory_order_relaxed);
	verticalHandlerCalls.fetch_add(1, std::memory_order_relaxed);
	lastActivity.store(LastActivity::Vertical, std::memory_order_relaxed);
	if (updatedValue != oldValue) {
		changedParameter = selectedParameter;
		changedParameterValue = updatedValue;
		parameterChangeDisplayExpiresAt = getSystemTime() + 1.0;
		parameterChangeOverlayTicks = kParameterChangeOverlayTicks;
	}
	sevenSegmentPage = 5;
	sevenSegmentTicks = 7;
	routine();
}

void routine() {
	if (!active.load(std::memory_order_acquire)) {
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

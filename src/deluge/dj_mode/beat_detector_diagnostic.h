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

#pragma once

#include "beat_detector.h"
#include <cstdint>

namespace deluge::dj_mode::beat_detector_diagnostic {

enum class TempoControlPath : uint8_t {
	None,
	PlaybackDispatch,
	InstrumentDispatch,
	TemporaryNudge,
	PermanentFine,
	PermanentCoarse,
	SwingIntervalDisplay,
	SwingIntervalAdjust,
	SwingAmountDisplay,
	SwingAmountAdjust,
	ClockNudge,
	ClockOutScale,
	NormalFine,
	NormalCoarse,
	TempoDisplay,
	AutomaticBpmOn,
	AutomaticBpmOff,
	Blocked,
};

struct RuntimeTelemetry {
	bool diagnosticActive{false};
	int32_t horizontalPending{0};
	int32_t horizontalTaken{0};
	int32_t verticalPending{0};
	int32_t verticalTaken{0};
	int32_t tempoPending{0};
	int32_t tempoTaken{0};
	int32_t upperGoldPending{0};
	int32_t upperGoldEdgesTaken{0};
	int32_t upperGoldDetents{0};
	int32_t lowerGoldPending{0};
	int32_t lowerGoldEdgesTaken{0};
	int32_t lowerGoldDetents{0};
	int32_t horizontalRawEdges{0};
	int32_t verticalRawEdges{0};
	int32_t tempoRawEdges{0};
	uint32_t horizontalIrqCount{0};
	uint32_t verticalIrqCount{0};
	uint32_t tempoIrqCount{0};
	uint32_t horizontalHandlerCalls{0};
	uint32_t verticalHandlerCalls{0};
	uint8_t selectedBefore{0};
	uint8_t selectedAfter{0};
	uint8_t parameterBefore{0};
	uint8_t parameterAfter{0};
	beat_detector::TuningParameters detectorScanTuning{};
	uint32_t detectorScanCount{0};
	bool tempoButtonPressed{false};
	bool shiftPressed{false};
	bool tabPressed{false};
	TempoControlPath tempoControlPath{TempoControlPath::None};
	uint32_t tempoHandlerCalls{0};
	int32_t tempoBpmBeforeTenths{0};
	int32_t tempoBpmAfterTenths{0};
	uint8_t lastActivity{0};
};

void start();
void stop();
void toggle();
bool isActive();
void recordQuadratureMovement(uint8_t encoderIndex, int8_t movement);
void recordEncoderIrqMovement(uint8_t encoderIndex, int8_t movement);
void recordEncoderQueueSnapshot(int32_t horizontalPending, int32_t verticalPending, int32_t tempoPending,
                                int32_t upperGoldPending, int32_t lowerGoldPending);
void recordDiagnosticEncoderDispatch(int32_t horizontalTaken, int32_t verticalTaken, int32_t upperGoldEdgesTaken,
                                     int32_t upperGoldDetents, int32_t lowerGoldEdgesTaken,
                                     int32_t lowerGoldDetents);
void recordTempoEncoderInput(int32_t tempoPending, int32_t tempoTaken, bool tempoButtonPressed, bool shiftPressed,
                             bool tabPressed);
void recordTempoButtonEvent(bool tempoButtonPressed, bool shiftPressed, bool tabPressed);
void recordTempoDispatchTarget(TempoControlPath path);
void recordTempoOutcome(TempoControlPath path, float bpmBefore, float bpmAfter);
void recordTempoActualBpm(float bpmAfter);
void recordDetectorScanTuning(const beat_detector::TuningParameters& tuning);
RuntimeTelemetry getRuntimeTelemetry();
void horizontalEncoderAction(int32_t offset);
void verticalEncoderAction(int32_t offset);
void routine();

} // namespace deluge::dj_mode::beat_detector_diagnostic

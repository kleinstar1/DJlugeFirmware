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

#include <cstdint>

namespace deluge::dj_mode::beat_detector {

enum class Status : uint8_t {
	NoInput,
	Searching,
	Locked,
	Error,
};

struct Snapshot {
	Status status{Status::NoInput};
	uint16_t bpmTenths{0};
	uint16_t appliedBpmTenths{0};
	uint8_t confidence{0};
	uint8_t phasePercent{0};
	uint32_t beatRange{0};
	bool hasAppliedBpm{false};
	bool automaticBpmApplicationEnabled{true};
};

struct TempoRangeBounds {
	uint32_t minimumBpm;
	uint32_t maximumBpm;
};

struct TuningParameters {
	uint8_t retainedConfidenceThreshold;
	uint8_t unlockConfirmations;
	uint8_t lockConfidenceThreshold;
	uint8_t lockStabilityScans;
};

bool init();
void tapRawLineInSample(int32_t left, int32_t right);
void processTask();
Snapshot getSnapshot();
uint32_t getBeatEventSequence();
uint32_t getLastBeatEventTime();
TempoRangeBounds getTempoRangeBounds(uint32_t range);
TuningParameters getTuningParameters();
void setTuningParameters(TuningParameters parameters);
void resetTuningParameters();
void setAutomaticBpmApplicationEnabled(bool enabled);

} // namespace deluge::dj_mode::beat_detector

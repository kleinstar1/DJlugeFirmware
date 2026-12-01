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

#include "beat_detector.h"

#include "NE10.h"
#include "definitions.h"
#include "dj_mode.h"
#include "beat_detector_diagnostic.h"
#include "dsp/fft/fft_config_manager.h"
#include "model/settings/runtime_feature_settings.h"
#include "model/song/song.h"
#include "playback/playback_handler.h"
#include "processing/engines/audio_engine.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <limits>

namespace deluge::dj_mode::beat_detector {
namespace {

constexpr uint32_t kFftSize = 1024;
constexpr uint32_t kHopSize = 256;
constexpr uint32_t kAnalysisRate = 22050;
constexpr uint32_t kSpectrumSize = kFftSize / 2 + 1;
constexpr uint32_t kFrequencyBandCount = 4;
constexpr uint32_t kHistorySize = 640;
constexpr uint32_t kInputQueueSize = 4096;
constexpr uint32_t kInputQueueMask = kInputQueueSize - 1;
constexpr uint32_t kMaximumLag = 160;
constexpr uint32_t kMinimumHistoryPeriods = 4;
constexpr uint32_t kMaximumInitialHistoryFrames = (4 * kAnalysisRate) / kHopSize;
constexpr uint64_t kLagNumerator = 60ULL * kAnalysisRate;
constexpr uint64_t kBpmTenthsNumerator = 10ULL * kLagNumerator;
constexpr uint32_t kSilenceThreshold = 200;
constexpr uint32_t kSilenceFramesBeforeNoInput = 43;
constexpr uint8_t kDefaultRetainedConfidenceThreshold = 30;
constexpr uint8_t kMinimumRetainedConfidenceThreshold = 20;
constexpr uint8_t kMaximumRetainedConfidenceThreshold = 40;
constexpr uint8_t kDefaultUnlockConfirmations = 8;
constexpr uint8_t kMinimumUnlockConfirmations = 8;
constexpr uint8_t kMaximumUnlockConfirmations = 16;
constexpr uint8_t kDefaultLockConfidenceThreshold = 45;
constexpr uint8_t kMinimumLockConfidenceThreshold = 40;
constexpr uint8_t kMaximumLockConfidenceThreshold = 65;
constexpr uint8_t kDefaultLockStabilityScans = 3;
constexpr uint8_t kMinimumLockStabilityScans = 3;
constexpr uint8_t kMaximumLockStabilityScans = 8;
constexpr uint32_t kCandidateLagToleranceQ8 = 128;

PLACE_SDRAM_BSS std::array<int16_t, kInputQueueSize> inputQueue{};
PLACE_SDRAM_BSS std::array<int16_t, kFftSize> frameSamples{};
PLACE_SDRAM_BSS std::array<uint8_t, kHistorySize> onsetHistory{};
PLACE_SDRAM_BSS std::array<uint8_t, kHistorySize> analysisHistory{};

alignas(16) PLACE_INTERNAL_FRUNK std::array<ne10_int32_t, kFftSize> fftInput{};
alignas(16) PLACE_INTERNAL_FRUNK std::array<ne10_fft_cpx_int32_t, kSpectrumSize> fftOutput{};
alignas(16) PLACE_INTERNAL_FRUNK std::array<int16_t, kFftSize> hannWindow{};
PLACE_INTERNAL_FRUNK std::array<uint32_t, kSpectrumSize> previousMagnitudes{};
std::array<uint16_t, kMaximumLag + 1> lagScores{};
std::array<uint16_t, kMaximumLag + 1> lagAlternation{};
ne10_fft_r2c_cfg_int32_t fftConfig = nullptr;
std::atomic<uint32_t> inputWriteIndex{0};
std::atomic<uint32_t> inputReadIndex{0};
std::atomic<bool> inputOverrun{false};
std::atomic<uint8_t> retainedConfidenceThreshold{kDefaultRetainedConfidenceThreshold};
std::atomic<uint8_t> unlockConfirmations{kDefaultUnlockConfirmations};
std::atomic<uint8_t> lockConfidenceThreshold{kDefaultLockConfidenceThreshold};
std::atomic<uint8_t> lockStabilityScans{kDefaultLockStabilityScans};
std::atomic<bool> automaticBpmApplicationEnabled{true};
std::atomic<bool> automaticBpmApplicationStateChanged{false};
std::atomic<uint32_t> beatEventSequence{0};
std::atomic<uint32_t> lastBeatEventTime{0};

Snapshot currentSnapshot{};
uint16_t appliedBpmTenths = 0;
bool hasAppliedBpm = false;
bool pendingTempoTransfer = false;
uint32_t frameWriteIndex = 0;
uint32_t frameSampleCount = 0;
uint32_t historyWriteIndex = 0;
uint32_t historyCount = 0;
uint32_t silentFrameCount = 0;
uint32_t scanHistoryCount = 0;
uint32_t scanMinimumLag = 0;
uint32_t scanMaximumLag = 0;
uint32_t scanLag = 0;
uint32_t scanMeanOnset = 0;
uint32_t lastLockedLagQ8 = 0;
uint32_t lastLockCandidateLagQ8 = 0;
uint32_t pendingLockedCandidateLagQ8 = 0;
uint32_t phaseIncrementQ16 = 0;
uint16_t phaseQ16 = 0;
uint8_t consecutiveLockCandidates = 0;
uint8_t consecutiveWeakCandidates = 0;
uint8_t consecutivePendingLockedCandidates = 0;
uint32_t freshApplicationCandidateLagQ8 = 0;
uint8_t consecutiveFreshApplicationCandidates = 0;
bool initialized = false;
bool enabledLastTaskCall = false;
bool hasPreviousSpectrum = false;
bool scanActive = false;
bool scanDirty = false;
bool phaseInitialized = false;
bool requireFreshApplicationConfirmation = false;
bool hasPreviousRawSample = false;
int32_t previousRawMono = 0;

void clearAnalysisState(Status status) {
	frameWriteIndex = 0;
	frameSampleCount = 0;
	historyWriteIndex = 0;
	historyCount = 0;
	silentFrameCount = 0;
	scanHistoryCount = 0;
	scanMinimumLag = 0;
	scanMaximumLag = 0;
	scanLag = 0;
	scanMeanOnset = 0;
	lastLockedLagQ8 = 0;
	lastLockCandidateLagQ8 = 0;
	pendingLockedCandidateLagQ8 = 0;
	phaseIncrementQ16 = 0;
	phaseQ16 = 0;
	consecutiveLockCandidates = 0;
	consecutiveWeakCandidates = 0;
	consecutivePendingLockedCandidates = 0;
	freshApplicationCandidateLagQ8 = 0;
	consecutiveFreshApplicationCandidates = 0;
	requireFreshApplicationConfirmation = false;
	hasPreviousSpectrum = false;
	scanActive = false;
	scanDirty = false;
	phaseInitialized = false;
	pendingTempoTransfer = false;
	currentSnapshot = Snapshot{.status = status};
	previousMagnitudes.fill(0);
	lagScores.fill(0);
}

void pushInputSample(int16_t sample) {
	const uint32_t write = inputWriteIndex.load(std::memory_order_relaxed);
	const uint32_t read = inputReadIndex.load(std::memory_order_acquire);
	if (write - read >= kInputQueueSize) {
		inputOverrun.store(true, std::memory_order_relaxed);
		return;
	}

	inputQueue[write & kInputQueueMask] = sample;
	inputWriteIndex.store(write + 1, std::memory_order_release);
}

uint32_t getMinimumTempoBpm(uint32_t range) {
	switch (range) {
	case static_cast<uint32_t>(RuntimeFeatureStateBeatRange::Low):
		return 45;
	case static_cast<uint32_t>(RuntimeFeatureStateBeatRange::High):
		return 140;
	case static_cast<uint32_t>(RuntimeFeatureStateBeatRange::Mid):
	default:
		return 90;
	}
}

uint32_t getMaximumTempoBpm(uint32_t range) {
	switch (range) {
	case static_cast<uint32_t>(RuntimeFeatureStateBeatRange::Low):
		return 95;
	case static_cast<uint32_t>(RuntimeFeatureStateBeatRange::High):
		return 240;
	case static_cast<uint32_t>(RuntimeFeatureStateBeatRange::Mid):
	default:
		return 150;
	}
}

void beginCorrelationScan() {
	const uint32_t range = runtimeFeatureSettings.get(RuntimeFeatureSettingType::DjLugeBeatRange);
	const uint32_t minBpm = getMinimumTempoBpm(range);
	const uint32_t maxBpm = getMaximumTempoBpm(range);
	scanMinimumLag = std::max<uint32_t>(1, kLagNumerator / (maxBpm * kHopSize));
	scanMaximumLag = std::min<uint32_t>(
	    kMaximumLag, (kLagNumerator + (minBpm * kHopSize) - 1) / (minBpm * kHopSize));

	const uint32_t requiredHistory =
	    std::min<uint32_t>(scanMaximumLag * kMinimumHistoryPeriods, kMaximumInitialHistoryFrames);
	if (historyCount < requiredHistory || scanMaximumLag < scanMinimumLag) {
		scanActive = false;
		scanDirty = false;
		return;
	}

	scanHistoryCount = historyCount;
	const uint32_t first = historyWriteIndex + kHistorySize - scanHistoryCount;
	uint32_t onsetSum = 0;
	for (uint32_t i = 0; i < scanHistoryCount; ++i) {
		uint32_t index = first + i;
		if (index >= kHistorySize) {
			index -= kHistorySize;
		}
		analysisHistory[i] = onsetHistory[index];
		onsetSum += analysisHistory[i];
	}
	scanMeanOnset = onsetSum / scanHistoryCount;

	scanLag = scanMinimumLag;
	lagScores.fill(0);
	lagAlternation.fill(0);
	scanActive = true;
	scanDirty = false;
}

uint32_t calculateLagScore(uint32_t lag, uint32_t& alternatingStrength) {
	uint64_t correlation = 0;
	uint64_t energyCurrent = 0;
	uint64_t energyDelayed = 0;
	uint32_t evenPeriodEnergy = 0;
	uint32_t oddPeriodEnergy = 0;

	for (uint32_t i = 0; i < scanHistoryCount; ++i) {
		const uint32_t rawValue = analysisHistory[i];
		const uint32_t value = rawValue > scanMeanOnset ? rawValue - scanMeanOnset : 0;
		if ((i / lag) & 1) {
			oddPeriodEnergy += value;
		}
		else {
			evenPeriodEnergy += value;
		}

		if (i >= lag) {
			const uint32_t rawDelayed = analysisHistory[i - lag];
			const uint32_t delayed = rawDelayed > scanMeanOnset ? rawDelayed - scanMeanOnset : 0;
			correlation += value * delayed;
			energyCurrent += value * value;
			energyDelayed += delayed * delayed;
		}
	}

	const uint64_t denominator = energyCurrent + energyDelayed;
	const uint32_t score =
	    denominator ? static_cast<uint32_t>((2 * correlation * 1000) / denominator) : 0;
	const uint32_t periodEnergy = evenPeriodEnergy + oddPeriodEnergy;
	alternatingStrength = periodEnergy
	                          ? (1000 * static_cast<uint32_t>(
	                                         std::abs(static_cast<int32_t>(evenPeriodEnergy)
	                                                  - static_cast<int32_t>(oddPeriodEnergy)))
	                             / periodEnergy)
	                          : 0;
	return std::min<uint32_t>(score, 1000);
}

uint32_t getCandidateTempoTenths(uint32_t lagQ8) {
	if (!lagQ8) {
		return 0;
	}
	return static_cast<uint32_t>((kBpmTenthsNumerator + lagQ8 / 2) / lagQ8);
}

uint32_t refineLagQ8(uint32_t bestLag) {
	if (bestLag <= scanMinimumLag || bestLag >= scanMaximumLag) {
		return bestLag * 256;
	}

	const int32_t left = lagScores[bestLag - 1];
	const int32_t center = lagScores[bestLag];
	const int32_t right = lagScores[bestLag + 1];
	const int32_t denominator = left - (2 * center) + right;
	if (!denominator) {
		return bestLag * 256;
	}
	const int32_t offsetQ8 = std::clamp<int32_t>(((left - right) * 128) / denominator, -128, 128);
	return static_cast<uint32_t>(static_cast<int32_t>(bestLag * 256) + offsetQ8);
}

uint16_t estimatePhaseQ16(uint32_t lag) {
	std::array<uint32_t, kMaximumLag> phaseEnergy{};
	const uint32_t samplesToCheck = std::min<uint32_t>(scanHistoryCount, lag * 4);
	for (uint32_t age = 0; age < samplesToCheck; ++age) {
		const uint32_t historyIndex = scanHistoryCount - 1 - age;
		const uint32_t value = analysisHistory[historyIndex];
		if (value > scanMeanOnset) {
			phaseEnergy[age % lag] += value - scanMeanOnset;
		}
	}

	uint32_t strongestPhase = 0;
	for (uint32_t phase = 1; phase < lag; ++phase) {
		if (phaseEnergy[phase] > phaseEnergy[strongestPhase]) {
			strongestPhase = phase;
		}
	}
	return static_cast<uint16_t>((strongestPhase * 65536) / lag);
}

void finishCorrelationScan() {
	deluge::dj_mode::beat_detector_diagnostic::recordDetectorScanTuning(getTuningParameters());
	const bool wasLocked = currentSnapshot.status == Status::Locked;
	uint32_t bestRawScore = 0;
	uint32_t bestAdjustedScore = 0;
	uint32_t selectedLag = scanMinimumLag;
	const uint32_t currentBpmTenths = currentSnapshot.bpmTenths;
	const bool useTempoContinuity = currentSnapshot.status == Status::Locked && !requireFreshApplicationConfirmation;
	const uint32_t currentLag = useTempoContinuity && currentBpmTenths
	                                ? static_cast<uint32_t>((kBpmTenthsNumerator + currentBpmTenths / 2)
	                                                        / currentBpmTenths)
	                                : 0;

	for (uint32_t lag = scanMinimumLag; lag <= scanMaximumLag; ++lag) {
		const uint32_t score = lagScores[lag];
		const uint32_t bpmTenths = getCandidateTempoTenths(lag * 256);
		const bool isNearDoubleTime = useTempoContinuity
		                              && bpmTenths * 10 >= currentBpmTenths * 18
		                              && bpmTenths * 10 <= currentBpmTenths * 22;
		const bool isNearHalfTime = useTempoContinuity
		                            && bpmTenths * 20 >= currentBpmTenths * 9
		                            && bpmTenths * 20 <= currentBpmTenths * 11;
		uint32_t adjustedScore = score;
		if (isNearDoubleTime) {
			adjustedScore = (adjustedScore * (1000 - lagAlternation[lag] / 2)) / 1000;
		}
		else if (isNearHalfTime) {
			adjustedScore = (adjustedScore * 80) / 100;
		}
		else if (useTempoContinuity
		         && (bpmTenths * 100 < currentBpmTenths * 75 || bpmTenths * 100 > currentBpmTenths * 125)) {
			adjustedScore = (adjustedScore * 93) / 100;
		}

		if (adjustedScore > bestAdjustedScore || (adjustedScore == bestAdjustedScore && lag > selectedLag)) {
			bestAdjustedScore = adjustedScore;
			selectedLag = lag;
		}
		if (score > bestRawScore) {
			bestRawScore = score;
		}
	}

	uint32_t selectedScore = lagScores[selectedLag];
	const uint32_t currentLagFrames = currentLag / 256;
	if (currentSnapshot.status == Status::Locked && currentLagFrames >= scanMinimumLag
	    && currentLagFrames <= scanMaximumLag) {
		const uint32_t oldLag = currentLagFrames;
		const uint32_t localMinLag = std::max(scanMinimumLag, (oldLag * 3) / 4);
		const uint32_t localMaxLag = std::min(scanMaximumLag, (oldLag * 5 + 3) / 4);
		uint32_t bestLocalLag = oldLag;
		for (uint32_t lag = localMinLag; lag <= localMaxLag; ++lag) {
			if (lagScores[lag] > lagScores[bestLocalLag]) {
				bestLocalLag = lag;
			}
		}
		const uint32_t candidateBpmTenths = getCandidateTempoTenths(selectedLag * 256);
		const bool candidateIsOctave = (candidateBpmTenths * 10 >= currentBpmTenths * 18
		                                && candidateBpmTenths * 10 <= currentBpmTenths * 22)
		                               || (candidateBpmTenths * 20 >= currentBpmTenths * 9
		                                   && candidateBpmTenths * 20 <= currentBpmTenths * 11);
		if (candidateIsOctave && lagScores[bestLocalLag] * 135 >= selectedScore * 100) {
			selectedLag = bestLocalLag;
			selectedScore = lagScores[selectedLag];
		}
		else if (!candidateIsOctave && lagScores[bestLocalLag] * 100 >= bestRawScore * 88) {
			selectedLag = bestLocalLag;
			selectedScore = lagScores[selectedLag];
		}
	}

	uint32_t lagQ8 = refineLagQ8(selectedLag);
	const uint32_t bpmTenths = getCandidateTempoTenths(lagQ8);
	uint32_t competingPeakScore = 0;
	for (uint32_t lag = scanMinimumLag; lag <= scanMaximumLag; ++lag) {
		const uint32_t distance = lag > selectedLag ? lag - selectedLag : selectedLag - lag;
		if (distance <= 1) {
			continue;
		}
		const uint32_t score = lagScores[lag];
		const uint32_t leftScore = lag > scanMinimumLag ? lagScores[lag - 1] : 0;
		const uint32_t rightScore = lag < scanMaximumLag ? lagScores[lag + 1] : 0;
		if (score >= leftScore && score >= rightScore && (score > leftScore || score > rightScore)) {
			competingPeakScore = std::max(competingPeakScore, score);
		}
	}
	const uint32_t peakContrast =
	    selectedScore ? ((selectedScore - std::min(selectedScore, competingPeakScore)) * 100) / selectedScore : 0;
	const uint8_t confidence = static_cast<uint8_t>(
	    std::min<uint32_t>(100, std::min<uint32_t>(selectedScore / 10, peakContrast)));
	currentSnapshot.confidence = confidence;
	bool freshApplicationConfirmationCompleted = false;

	if (requireFreshApplicationConfirmation && automaticBpmApplicationEnabled.load(std::memory_order_relaxed)) {
		const uint8_t minimumFreshConfidence =
		    currentSnapshot.status == Status::Locked ? retainedConfidenceThreshold.load(std::memory_order_relaxed)
		                                             : lockConfidenceThreshold.load(std::memory_order_relaxed);
		if (confidence >= minimumFreshConfidence) {
			const uint32_t lagDifference =
			    lagQ8 > freshApplicationCandidateLagQ8 ? lagQ8 - freshApplicationCandidateLagQ8
			                                          : freshApplicationCandidateLagQ8 - lagQ8;
			if (consecutiveFreshApplicationCandidates == 0 || lagDifference > kCandidateLagToleranceQ8) {
				consecutiveFreshApplicationCandidates = 1;
			}
			else {
				consecutiveFreshApplicationCandidates = std::min<uint8_t>(
				    static_cast<uint8_t>(consecutiveFreshApplicationCandidates + 1),
				    lockStabilityScans.load(std::memory_order_relaxed));
			}
			freshApplicationCandidateLagQ8 = lagQ8;
			if (consecutiveFreshApplicationCandidates >= lockStabilityScans.load(std::memory_order_relaxed)) {
				requireFreshApplicationConfirmation = false;
				freshApplicationConfirmationCompleted = true;
			}
		}
		else {
			consecutiveFreshApplicationCandidates = 0;
			freshApplicationCandidateLagQ8 = 0;
		}
	}

	if (currentSnapshot.status == Status::Locked) {
		const uint8_t minimumRetainedConfidence = retainedConfidenceThreshold.load(std::memory_order_relaxed);
		const uint8_t requiredUnlockConfirmations = unlockConfirmations.load(std::memory_order_relaxed);
		if (confidence < minimumRetainedConfidence) {
			consecutiveWeakCandidates =
			    std::min<uint8_t>(consecutiveWeakCandidates + 1, requiredUnlockConfirmations);
			consecutivePendingLockedCandidates = 0;
			pendingLockedCandidateLagQ8 = 0;
			if (consecutiveWeakCandidates >= requiredUnlockConfirmations) {
				currentSnapshot.status = Status::Searching;
				currentSnapshot.bpmTenths = 0;
				consecutiveLockCandidates = 0;
				consecutivePendingLockedCandidates = 0;
				pendingLockedCandidateLagQ8 = 0;
				phaseInitialized = false;
				consecutiveFreshApplicationCandidates = 0;
				freshApplicationCandidateLagQ8 = 0;
			}
		}
		else {
			consecutiveWeakCandidates = 0;
			const uint32_t previousBpm = currentSnapshot.bpmTenths;
			const bool isNearOctave = (bpmTenths * 10 >= previousBpm * 18 && bpmTenths * 10 <= previousBpm * 22)
			                          || (bpmTenths * 20 >= previousBpm * 9 && bpmTenths * 20 <= previousBpm * 11);
			const uint32_t previousLagQ8 = lastLockedLagQ8;
			const uint32_t previousLag = previousLagQ8 / 256;
			const bool previousCandidateInRange =
			    previousLag >= scanMinimumLag && previousLag <= scanMaximumLag;
			bool acceptCandidate = !isNearOctave || !previousCandidateInRange;
			if (!isNearOctave || !previousCandidateInRange
			    || selectedScore * 100 >= lagScores[previousLag] * 135) {
				acceptCandidate = true;
			}

			const uint32_t bpmDifference =
			    bpmTenths > previousBpm ? bpmTenths - previousBpm : previousBpm - bpmTenths;
			const bool isSignificantChange = bpmDifference * 100 > previousBpm * 2;
			bool significantChangeConfirmed = false;
			if (acceptCandidate && isSignificantChange) {
				const uint32_t pendingLagDifference =
				    lagQ8 > pendingLockedCandidateLagQ8 ? lagQ8 - pendingLockedCandidateLagQ8
				                                       : pendingLockedCandidateLagQ8 - lagQ8;
				const uint8_t requiredStableScans = lockStabilityScans.load(std::memory_order_relaxed);
				if (consecutivePendingLockedCandidates == 0
				    || pendingLagDifference > kCandidateLagToleranceQ8) {
					consecutivePendingLockedCandidates = 1;
				}
				else {
					consecutivePendingLockedCandidates = std::min<uint8_t>(
					    static_cast<uint8_t>(consecutivePendingLockedCandidates + 1), requiredStableScans);
				}
				pendingLockedCandidateLagQ8 = lagQ8;
				significantChangeConfirmed = consecutivePendingLockedCandidates >= requiredStableScans;
				acceptCandidate = significantChangeConfirmed;
			}
			else {
				consecutivePendingLockedCandidates = 0;
				pendingLockedCandidateLagQ8 = 0;
			}
			if (acceptCandidate) {
				currentSnapshot.bpmTenths =
				    static_cast<uint16_t>((previousBpm * 3 + bpmTenths + 2) / 4);
				lastLockedLagQ8 = lagQ8;
				consecutivePendingLockedCandidates = 0;
				pendingLockedCandidateLagQ8 = 0;
				if ((freshApplicationConfirmationCompleted
				     || (significantChangeConfirmed && !requireFreshApplicationConfirmation))
				    && automaticBpmApplicationEnabled.load(std::memory_order_relaxed)) {
					pendingTempoTransfer = true;
				}
			}

			const uint32_t phaseLag = std::max<uint32_t>(1, (acceptCandidate ? lagQ8 : previousLagQ8) / 256);
			const uint16_t targetPhase = estimatePhaseQ16(phaseLag);
			if (!phaseInitialized) {
				phaseQ16 = targetPhase;
				phaseInitialized = true;
			}
			else {
				int32_t phaseError = (static_cast<int32_t>(targetPhase) - phaseQ16 + 32768) & 0xFFFF;
				phaseError -= 32768;
				phaseQ16 = static_cast<uint16_t>(phaseQ16 + phaseError / 4);
			}
			phaseIncrementQ16 = static_cast<uint32_t>((65536ULL * 256)
			                                          / (acceptCandidate ? lagQ8 : previousLagQ8));
			currentSnapshot.phasePercent = static_cast<uint8_t>((phaseQ16 * 100U) >> 16);
		}
	}
	else if (confidence >= lockConfidenceThreshold.load(std::memory_order_relaxed)) {
		const uint8_t requiredStabilityScans = lockStabilityScans.load(std::memory_order_relaxed);
		// Half a lag frame bounds lock acquisition to the resolution of the integer-lag correlation search.
		const uint32_t candidateLagDifference =
		    lagQ8 > lastLockCandidateLagQ8 ? lagQ8 - lastLockCandidateLagQ8 : lastLockCandidateLagQ8 - lagQ8;
		if (consecutiveLockCandidates == 0 || candidateLagDifference > kCandidateLagToleranceQ8) {
			consecutiveLockCandidates = 1;
		}
		else {
			consecutiveLockCandidates =
			    std::min<uint8_t>(static_cast<uint8_t>(consecutiveLockCandidates + 1), requiredStabilityScans);
		}
		lastLockCandidateLagQ8 = lagQ8;
		if (consecutiveLockCandidates >= requiredStabilityScans) {
			currentSnapshot.status = Status::Locked;
			currentSnapshot.bpmTenths = static_cast<uint16_t>(bpmTenths);
			pendingTempoTransfer =
			    !wasLocked && automaticBpmApplicationEnabled.load(std::memory_order_relaxed)
			    && !requireFreshApplicationConfirmation;
			lastLockedLagQ8 = lagQ8;
			phaseQ16 = estimatePhaseQ16(selectedLag);
			phaseInitialized = true;
			phaseIncrementQ16 = static_cast<uint32_t>((65536ULL * 256) / lagQ8);
			currentSnapshot.phasePercent = static_cast<uint8_t>((phaseQ16 * 100U) >> 16);
			consecutiveWeakCandidates = 0;
		}
	}
	else {
		consecutiveLockCandidates = 0;
		lastLockCandidateLagQ8 = 0;
	}

	scanActive = false;
	if (!automaticBpmApplicationEnabled.load(std::memory_order_relaxed)) {
		pendingTempoTransfer = false;
	}
	if (currentSnapshot.status != Status::Locked) {
		pendingTempoTransfer = false;
	}
	if (scanDirty) {
		beginCorrelationScan();
	}
}

void transferLockedTempoIfPending() {
	if (!pendingTempoTransfer || !automaticBpmApplicationEnabled.load(std::memory_order_relaxed)) {
		return;
	}
	if (currentSnapshot.status != Status::Locked) {
		pendingTempoTransfer = false;
		return;
	}
	if (currentSnapshot.confidence < retainedConfidenceThreshold.load(std::memory_order_relaxed)) {
		return;
	}
	if (!currentSong || playbackHandler.isExternalClockActive()) {
		return;
	}

	playbackHandler.cancelDJTempoNudgeForTempoChange();
	currentSong->setBPM(static_cast<float>(currentSnapshot.bpmTenths) / 10.0f, false);
	appliedBpmTenths = currentSnapshot.bpmTenths;
	hasAppliedBpm = true;
	pendingTempoTransfer = false;
}

void processOneCorrelationLag() {
	uint32_t ignoredAlternation = 0;
	const uint32_t score = calculateLagScore(scanLag, ignoredAlternation);
	lagScores[scanLag] = static_cast<uint16_t>(score);
	lagAlternation[scanLag] = static_cast<uint16_t>(ignoredAlternation);
	if (scanLag >= scanMaximumLag) {
		finishCorrelationScan();
	}
	else {
		++scanLag;
	}
}

void processFrame() {
	uint64_t sampleEnergy = 0;
	for (uint32_t i = 0; i < kFftSize; ++i) {
		const int16_t sample = frameSamples[(frameWriteIndex + i) & (kFftSize - 1)];
		sampleEnergy += static_cast<int32_t>(sample) * sample;
		const int32_t q31Sample = static_cast<int32_t>(sample) * 65536;
		fftInput[i] = static_cast<ne10_int32_t>((static_cast<int64_t>(q31Sample) * hannWindow[i]) >> 15);
	}

	ne10_fft_r2c_1d_int32_neon(fftOutput.data(), fftInput.data(), fftConfig, false);

	std::array<uint64_t, kFrequencyBandCount> bandFlux{};
	std::array<uint64_t, kFrequencyBandCount> bandMagnitudes{};
	uint64_t flux = 0;
	uint64_t totalMagnitude = 0;
	for (uint32_t bin = 1; bin < kSpectrumSize - 1; ++bin) {
		const int64_t real = fftOutput[bin].r;
		const int64_t imaginary = fftOutput[bin].i;
		const uint32_t magnitude = static_cast<uint32_t>(
		    std::min<uint64_t>(static_cast<uint64_t>(std::abs(real) + std::abs(imaginary)),
		                       std::numeric_limits<uint32_t>::max()));
		const uint32_t band = bin < 12 ? 0 : bin < 47 ? 1 : bin < 140 ? 2 : 3;
		bandMagnitudes[band] += magnitude;
		totalMagnitude += magnitude;
		if (hasPreviousSpectrum && magnitude > previousMagnitudes[bin]) {
			const uint32_t increase = magnitude - previousMagnitudes[bin];
			flux += increase;
			bandFlux[band] += increase;
		}
		previousMagnitudes[bin] = magnitude;
	}
	hasPreviousSpectrum = true;

	uint64_t activeBandFlux = 0;
	uint32_t activeBandCount = 0;
	for (uint32_t band = 0; band < kFrequencyBandCount; ++band) {
		if (!bandMagnitudes[band] || bandMagnitudes[band] * 64 < totalMagnitude) {
			continue;
		}
		activeBandFlux += (bandFlux[band] * 255) / bandMagnitudes[band];
		++activeBandCount;
	}
	const uint64_t broadbandOnset = totalMagnitude ? (flux * 255) / totalMagnitude : 0;
	const uint64_t bandBalancedOnset =
	    activeBandCount ? activeBandFlux / activeBandCount : broadbandOnset;

	const bool hasInput = sampleEnergy >= static_cast<uint64_t>(kFftSize) * kSilenceThreshold * kSilenceThreshold;
	if (!hasInput) {
		silentFrameCount = std::min<uint32_t>(silentFrameCount + 1, kSilenceFramesBeforeNoInput);
		if (silentFrameCount >= kSilenceFramesBeforeNoInput && currentSnapshot.status != Status::NoInput) {
			clearAnalysisState(Status::NoInput);
		}
		return;
	}

	silentFrameCount = 0;
	if (currentSnapshot.status != Status::Locked) {
		currentSnapshot.status = Status::Searching;
	}
	const uint8_t onset =
	    static_cast<uint8_t>(std::min<uint64_t>(255, (broadbandOnset + bandBalancedOnset) / 2));
	onsetHistory[historyWriteIndex] = onset;
	historyWriteIndex = (historyWriteIndex + 1) % kHistorySize;
	historyCount = std::min<uint32_t>(historyCount + 1, kHistorySize);

	if (currentSnapshot.status == Status::Locked) {
		const uint32_t advancedPhase = static_cast<uint32_t>(phaseQ16) + phaseIncrementQ16;
		if (advancedPhase >= 65536) {
			const uint32_t queuedInputSamples =
			    inputWriteIndex.load(std::memory_order_acquire) - inputReadIndex.load(std::memory_order_relaxed);
			const uint32_t beatTime = AudioEngine::audioSampleTimer - queuedInputSamples * 2;
			lastBeatEventTime.store(beatTime, std::memory_order_relaxed);
			beatEventSequence.fetch_add(1, std::memory_order_release);
		}
		phaseQ16 = static_cast<uint16_t>(advancedPhase);
		currentSnapshot.phasePercent = static_cast<uint8_t>((phaseQ16 * 100U) >> 16);
	}

	if (scanActive) {
		scanDirty = true;
	}
	else {
		beginCorrelationScan();
	}
}

} // namespace

TempoRangeBounds getTempoRangeBounds(uint32_t range) {
	return {getMinimumTempoBpm(range), getMaximumTempoBpm(range)};
}

TuningParameters getTuningParameters() {
	return {retainedConfidenceThreshold.load(std::memory_order_relaxed),
	        unlockConfirmations.load(std::memory_order_relaxed),
	        lockConfidenceThreshold.load(std::memory_order_relaxed),
	        lockStabilityScans.load(std::memory_order_relaxed)};
}

void setTuningParameters(TuningParameters parameters) {
	retainedConfidenceThreshold.store(
	    std::clamp(parameters.retainedConfidenceThreshold, kMinimumRetainedConfidenceThreshold,
	               kMaximumRetainedConfidenceThreshold),
	    std::memory_order_relaxed);
	unlockConfirmations.store(
	    std::clamp(parameters.unlockConfirmations, kMinimumUnlockConfirmations, kMaximumUnlockConfirmations),
	    std::memory_order_relaxed);
	lockConfidenceThreshold.store(
	    std::clamp(parameters.lockConfidenceThreshold, kMinimumLockConfidenceThreshold,
	               kMaximumLockConfidenceThreshold),
	    std::memory_order_relaxed);
	lockStabilityScans.store(
	    std::clamp(parameters.lockStabilityScans, kMinimumLockStabilityScans, kMaximumLockStabilityScans),
	    std::memory_order_relaxed);
}

void resetTuningParameters() {
	retainedConfidenceThreshold.store(kDefaultRetainedConfidenceThreshold, std::memory_order_relaxed);
	unlockConfirmations.store(kDefaultUnlockConfirmations, std::memory_order_relaxed);
	lockConfidenceThreshold.store(kDefaultLockConfidenceThreshold, std::memory_order_relaxed);
	lockStabilityScans.store(kDefaultLockStabilityScans, std::memory_order_relaxed);
}

void setAutomaticBpmApplicationEnabled(bool enabled) {
	const bool previous = automaticBpmApplicationEnabled.exchange(enabled, std::memory_order_relaxed);
	if (previous != enabled) {
		automaticBpmApplicationStateChanged.store(true, std::memory_order_release);
	}
}

bool init() {
	if (initialized) {
		return fftConfig != nullptr;
	}
	initialized = true;
	fftConfig = FFTConfigManager::getConfig(10);
	if (!fftConfig) {
		clearAnalysisState(Status::Error);
		return false;
	}

	for (uint32_t i = 0; i < kFftSize; ++i) {
		const float window = 0.5f - 0.5f * std::cos((2.0f * 3.14159265358979323846f * i) / (kFftSize - 1));
		hannWindow[i] = static_cast<int16_t>(window * 32767.0f + 0.5f);
	}
	clearAnalysisState(Status::NoInput);
	return true;
}

void tapRawLineInSample(int32_t left, int32_t right) {
	const int32_t mono = (left >> 1) + (right >> 1);
	if (!hasPreviousRawSample) {
		previousRawMono = mono;
		hasPreviousRawSample = true;
		return;
	}

	const int64_t averaged = (static_cast<int64_t>(previousRawMono) + mono) / 2;
	hasPreviousRawSample = false;
	const int32_t sample = static_cast<int32_t>(averaged >> 16);
	pushInputSample(static_cast<int16_t>(std::clamp<int32_t>(sample, -32768, 32767)));
}

void processTask() {
	if (!initialized || !fftConfig) {
		return;
	}
	if (automaticBpmApplicationStateChanged.exchange(false, std::memory_order_acquire)) {
		pendingTempoTransfer = false;
		consecutiveFreshApplicationCandidates = 0;
		freshApplicationCandidateLagQ8 = 0;
		requireFreshApplicationConfirmation = automaticBpmApplicationEnabled.load(std::memory_order_relaxed);
		if (requireFreshApplicationConfirmation) {
			inputReadIndex.store(inputWriteIndex.load(std::memory_order_acquire), std::memory_order_release);
			inputOverrun.store(false, std::memory_order_relaxed);
			hasPreviousSpectrum = false;
			previousMagnitudes.fill(0);
			historyCount = 0;
			historyWriteIndex = 0;
			scanHistoryCount = 0;
			scanActive = false;
			scanDirty = false;
			onsetHistory.fill(0);
			analysisHistory.fill(0);
			lagScores.fill(0);
			consecutiveLockCandidates = 0;
			lastLockCandidateLagQ8 = 0;
			consecutivePendingLockedCandidates = 0;
			pendingLockedCandidateLagQ8 = 0;
		}
	}
	if (!deluge::dj_mode::isEnabled()) {
		if (enabledLastTaskCall) {
			inputReadIndex.store(inputWriteIndex.load(std::memory_order_acquire), std::memory_order_release);
			inputOverrun.store(false, std::memory_order_relaxed);
			clearAnalysisState(Status::NoInput);
			hasPreviousRawSample = false;
		}
		enabledLastTaskCall = false;
		return;
	}

	if (!enabledLastTaskCall) {
		inputReadIndex.store(inputWriteIndex.load(std::memory_order_acquire), std::memory_order_release);
		inputOverrun.store(false, std::memory_order_relaxed);
		clearAnalysisState(Status::NoInput);
		hasPreviousRawSample = false;
		enabledLastTaskCall = true;
		return;
	}

	if (inputOverrun.exchange(false, std::memory_order_relaxed)) {
		inputReadIndex.store(inputWriteIndex.load(std::memory_order_acquire), std::memory_order_release);
		clearAnalysisState(Status::Searching);
	}
	else {
		const uint32_t read = inputReadIndex.load(std::memory_order_relaxed);
		const uint32_t write = inputWriteIndex.load(std::memory_order_acquire);
		if (write - read >= kHopSize) {
			for (uint32_t i = 0; i < kHopSize; ++i) {
				frameSamples[frameWriteIndex] = inputQueue[(read + i) & kInputQueueMask];
				frameWriteIndex = (frameWriteIndex + 1) & (kFftSize - 1);
			}
			inputReadIndex.store(read + kHopSize, std::memory_order_release);
			frameSampleCount = std::min<uint32_t>(frameSampleCount + kHopSize, kFftSize);
			if (frameSampleCount == kFftSize) {
				processFrame();
			}
		}
	}

	if (scanActive) {
		processOneCorrelationLag();
	}
	transferLockedTempoIfPending();
}

Snapshot getSnapshot() {
	Snapshot result = currentSnapshot;
	result.beatRange = runtimeFeatureSettings.get(RuntimeFeatureSettingType::DjLugeBeatRange);
	result.appliedBpmTenths = appliedBpmTenths;
	result.hasAppliedBpm = hasAppliedBpm;
	result.automaticBpmApplicationEnabled = automaticBpmApplicationEnabled.load(std::memory_order_relaxed);
	return result;
}

uint32_t getBeatEventSequence() {
	return beatEventSequence.load(std::memory_order_acquire);
}

uint32_t getLastBeatEventTime() {
	return lastBeatEventTime.load(std::memory_order_relaxed);
}

} // namespace deluge::dj_mode::beat_detector

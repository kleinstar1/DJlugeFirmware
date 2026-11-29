/*
 * Copyright © 2021-2023 Synthstrom Audible Limited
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

#include "settings.h"
#include "devSysexSetting.h"
#include "dj_mode/beat_detector.h"
#include "dj_mode/beat_detector_diagnostic.h"
#include "dj_mode.h"
#include "emulated_display.h"
#include "hid/display/display.h"
#include "hid/display/oled_canvas/canvas.h"
#include "printf.h"
#include "setting.h"
#include "shift_is_sticky.h"
#include <array>
#include <string_view>

extern deluge::gui::menu_item::runtime_feature::Setting runtimeFeatureSettingMenuItem;

namespace deluge::gui::menu_item::runtime_feature {

// A SettingToggle that is only relevant (and thus only shown) when an OLED display is
// active — real or emulated. Used for features that have no effect in 7-segment mode.
class OledOnlySettingToggle : public SettingToggle {
public:
	using SettingToggle::SettingToggle;
	bool isRelevant(ModControllableAudio*, int32_t) const override { return display->haveOLED(); }
};

// The RoundedCorners toggle additionally pushes its value into the Canvas drawing flag,
// so the low-level primitives don't have to read runtime feature settings themselves.
class RoundedCornersSettingToggle final : public OledOnlySettingToggle {
public:
	using OledOnlySettingToggle::OledOnlySettingToggle;
	void writeCurrentValue() override {
		OledOnlySettingToggle::writeCurrentValue();
		hid::display::oled_canvas::Canvas::roundedCornersEnabled =
		    runtimeFeatureSettings.isOn(RuntimeFeatureSettingType::RoundedCorners);
	}
};

class BeatRangeSetting final : public Setting {
public:
	using Setting::Setting;

	deluge::vector<std::string_view> getOptions(OptType) override {
		constexpr std::array<uint32_t, 3> ranges{
		    static_cast<uint32_t>(RuntimeFeatureStateBeatRange::Low),
		    static_cast<uint32_t>(RuntimeFeatureStateBeatRange::Mid),
		    static_cast<uint32_t>(RuntimeFeatureStateBeatRange::High),
		};
		constexpr std::array<deluge::l10n::String, 3> names{
		    deluge::l10n::String::STRING_FOR_DJLUGE_BEAT_RANGE_LOW,
		    deluge::l10n::String::STRING_FOR_DJLUGE_BEAT_RANGE_MID,
		    deluge::l10n::String::STRING_FOR_DJLUGE_BEAT_RANGE_HIGH,
		};
		deluge::vector<std::string_view> options;
		for (size_t i = 0; i < ranges.size(); ++i) {
			const auto bounds = deluge::dj_mode::beat_detector::getTempoRangeBounds(ranges[i]);
			const auto name = deluge::l10n::getView(names[i]);
			snprintf_(optionLabels_[i], sizeof(optionLabels_[i]), "%.*s (%u-%u BPM)",
			          static_cast<int>(name.size()), name.data(), static_cast<unsigned>(bounds.minimumBpm),
			          static_cast<unsigned>(bounds.maximumBpm));
			options.emplace_back(optionLabels_[i]);
		}
		return options;
	}

	void writeCurrentValue() override {
		Setting::writeCurrentValue();
		runtimeFeatureSettings.writeSettingsToFile();
	}

private:
	char optionLabels_[3][32]{};
};

class BeatDetectorDiagnostic final : public MenuItem {
public:
	BeatDetectorDiagnostic()
	    : MenuItem(deluge::l10n::String::STRING_FOR_COMMUNITY_FEATURE_BEAT_DETECTOR) {}

	bool isRelevant(ModControllableAudio*, int32_t) const override { return deluge::dj_mode::isEnabled(); }
	void beginSession(MenuItem*) override { deluge::dj_mode::beat_detector_diagnostic::start(); }
	void endSession() override { deluge::dj_mode::beat_detector_diagnostic::stop(); }
	MenuItem* selectButtonPress() override {
		deluge::dj_mode::beat_detector_diagnostic::toggle();
		return NO_NAVIGATION;
	}
	ActionResult buttonAction(deluge::hid::Button b, bool on, bool) override {
		if (on && b == deluge::hid::button::BACK) {
			deluge::dj_mode::beat_detector_diagnostic::stop();
		}
		return ActionResult::NOT_DEALT_WITH;
	}
};

// Generic menu item instances
SettingToggle menuDrumRandomizer(RuntimeFeatureSettingType::DrumRandomizer);
SettingToggle menuFineTempo(RuntimeFeatureSettingType::FineTempoKnob);
SettingToggle menuQuantize(RuntimeFeatureSettingType::Quantize);
SettingToggle menuCatchNotes(RuntimeFeatureSettingType::CatchNotes);
SettingToggle menuDeleteUnusedKitRows(RuntimeFeatureSettingType::DeleteUnusedKitRows);
SettingToggle menuAltGoldenKnobDelayParams(RuntimeFeatureSettingType::AltGoldenKnobDelayParams);
Setting menuSyncScalingAction(RuntimeFeatureSettingType::SyncScalingAction);
DevSysexSetting menuDevSysexAllowed(RuntimeFeatureSettingType::DevSysexAllowed);
SettingToggle menuHighlightIncomingNotes(RuntimeFeatureSettingType::HighlightIncomingNotes);
SettingToggle menuDisplayNornsLayout(RuntimeFeatureSettingType::DisplayNornsLayout);
ShiftIsSticky menuShiftIsSticky{};
SettingToggle menuLightShiftLed(RuntimeFeatureSettingType::LightShiftLed);
SettingToggle menuEnableDX7Engine(RuntimeFeatureSettingType::EnableDX7Engine);
EmulatedDisplay menuEmulatedDisplay{};
SettingToggle menuEnableKeyboardViewSidebarMenuExit(RuntimeFeatureSettingType::EnableKeyboardViewSidebarMenuExit);
SettingToggle menuEnableLaunchEventPlayhead(RuntimeFeatureSettingType::EnableLaunchEventPlayhead);
SettingToggle menuDisplayChordLayout(RuntimeFeatureSettingType::DisplayChordKeyboard);
SettingToggle menuAlternativePlaybackStartBehaviour(RuntimeFeatureSettingType::AlternativePlaybackStartBehaviour);
SettingToggle menuEnableGridViewLoopPads(RuntimeFeatureSettingType::EnableGridViewLoopPads);
SettingToggle menuAlternativeTapTempoBehaviour(RuntimeFeatureSettingType::AlternativeTapTempoBehaviour);
OledOnlySettingToggle menuHorizontalMenus(RuntimeFeatureSettingType::HorizontalMenus);
SettingToggle menuTrimFromStartOfAudioClip(RuntimeFeatureSettingType::TrimFromStartOfAudioClip);
SettingToggle menuShowBatteryLevel(RuntimeFeatureSettingType::ShowBatteryLevel);
RoundedCornersSettingToggle menuRoundedCorners(RuntimeFeatureSettingType::RoundedCorners);
Setting menuShortcutOverlay(RuntimeFeatureSettingType::ShortcutOverlay);
BeatRangeSetting menuBeatRange(RuntimeFeatureSettingType::DjLugeBeatRange);
BeatDetectorDiagnostic menuBeatDetectorDiagnostic;

std::array<MenuItem*, 2> djLugeSubMenuEntries{&menuBeatRange, &menuBeatDetectorDiagnostic};
Submenu menuDJLuge(deluge::l10n::String::STRING_FOR_COMMUNITY_FEATURE_DJLUGE,
                   deluge::l10n::String::STRING_FOR_COMMUNITY_FEATURE_DJLUGE,
                   djLugeSubMenuEntries);

std::array<MenuItem*, RuntimeFeatureSettingType::MaxElement - kNonTopLevelSettings> subMenuEntries{
    &menuDrumRandomizer,
    &menuFineTempo,
    &menuQuantize,
    &menuCatchNotes,
    &menuDeleteUnusedKitRows,
    &menuAltGoldenKnobDelayParams,
    &menuDevSysexAllowed,
    &menuSyncScalingAction,
    &menuHighlightIncomingNotes,
    &menuDisplayNornsLayout,
    &menuShiftIsSticky,
    &menuLightShiftLed,
    &menuEnableDX7Engine,
    &menuEmulatedDisplay,
    &menuEnableKeyboardViewSidebarMenuExit,
    &menuEnableLaunchEventPlayhead,
    &menuDisplayChordLayout,
    &menuAlternativePlaybackStartBehaviour,
    &menuEnableGridViewLoopPads,
    &menuAlternativeTapTempoBehaviour,
    &menuHorizontalMenus,
    &menuRoundedCorners,
    &menuTrimFromStartOfAudioClip,
    &menuShowBatteryLevel,
    &menuShortcutOverlay,
    &menuDJLuge};

Settings::Settings(l10n::String name, l10n::String title) : menu_item::Submenu(name, title, subMenuEntries) {
}

} // namespace deluge::gui::menu_item::runtime_feature

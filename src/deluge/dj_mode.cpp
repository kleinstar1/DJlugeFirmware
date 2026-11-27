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

#include "dj_mode.h"
#include "gui/ui_timer_manager.h"
#include "hid/display/display.h"
#include "hid/display/oled.h"
#include "hid/led/indicator_leds.h"

namespace deluge::dj_mode {
namespace {
bool enabled = false;
}

bool isEnabled() {
	return enabled;
}

void toggle() {
	enabled = !enabled;

	if (display->haveOLED()) {
		deluge::hid::display::OLED::showDJModeOverlay(enabled);
	}
	else {
		display->popupTextTemporary(enabled ? "ON" : "OFF", PopupType::NOTIFICATION);
	}

	if (!uiTimerManager.isTimerSet(TimerName::MIDI_LEARN_FLASH)
	    && indicator_leds::getLedBlinkerIndex(IndicatorLED::TAP_TEMPO) == 255) {
		indicator_leds::blinkLed(IndicatorLED::TAP_TEMPO, 1, 1);
	}
}

} // namespace deluge::dj_mode

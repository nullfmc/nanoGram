/*
This file is part of nanoGram, an unofficial Telegram Desktop fork.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

#include "settings/settings_type.h"

namespace Ui {
class VerticalLayout;
} // namespace Ui

namespace Nano {

// The "Plugins" row of the nanoGram settings that opens the plugins page.
void AddPluginsButton(
	not_null<Ui::VerticalLayout*> container,
	Fn<void(::Settings::Type)> showOther);

} // namespace Nano

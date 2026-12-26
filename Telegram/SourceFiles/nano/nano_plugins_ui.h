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

class DocumentData;

namespace Data {
struct FileOrigin;
} // namespace Data

namespace Nano {

// A click on a .nano file in a chat: downloads it and offers to install.
// Returns false for all the other files.
bool OpenPluginDocument(
	not_null<DocumentData*> document,
	const Data::FileOrigin &origin);

// The "Plugins" row of the nanoGram settings that opens the plugins page.
void AddPluginsButton(
	not_null<Ui::VerticalLayout*> container,
	Fn<void(::Settings::Type)> showOther);

} // namespace Nano

/*
This file is part of nanoGram, an unofficial Telegram Desktop fork.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

class HistoryItem;

namespace Ui {
class PopupMenu;
} // namespace Ui

namespace Window {
class SessionController;
} // namespace Window

namespace Nano {

// nanoHack: keeps messages others delete (marked "deleted") and the earlier
// versions of edited messages, until nanoGram is closed. Off by default.
[[nodiscard]] bool KeepDeleted();
[[nodiscard]] bool KeepEdits();

// Returns true if the item was kept and must not be destroyed.
[[nodiscard]] bool KeepDeletedItem(not_null<HistoryItem*> item);
[[nodiscard]] bool IsDeletedItem(not_null<const HistoryItem*> item);

void RememberEdit(
	not_null<HistoryItem*> item,
	const TextWithEntities &was,
	const TextWithEntities &now);

void AddEditHistoryAction(
	not_null<Ui::PopupMenu*> menu,
	not_null<Window::SessionController*> controller,
	not_null<HistoryItem*> item);

} // namespace Nano

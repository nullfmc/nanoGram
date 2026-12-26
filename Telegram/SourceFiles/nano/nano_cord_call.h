/*
This file is part of nanoGram,
an unofficial fork of Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

namespace Ui {
class RpWidget;
} // namespace Ui

namespace Calls {
class Call;
} // namespace Calls

class UserData;

namespace Window {
class SessionController;
} // namespace Window

namespace Nano::Cord {

// Calls of nanoCord live in the main window: a stage above the chat,
// a card for the incoming ones and a line over the panel with the name.
// Returns false when the usual window of the call should be shown.
[[nodiscard]] bool TakeCall(not_null<Calls::Call*> call);

// Opens the chat with the stage, false when there is no stage for the call.
bool ShowCall(not_null<Calls::Call*> call);

// Has zero height while there is no call with the user.
[[nodiscard]] not_null<Ui::RpWidget*> CreateCallStage(
	not_null<QWidget*> parent,
	not_null<Window::SessionController*> controller,
	not_null<UserData*> user);

[[nodiscard]] QString CallStatus(not_null<Calls::Call*> call);
void ToggleCallMuted(not_null<Calls::Call*> call);

} // namespace Nano::Cord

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
class GroupCall;
} // namespace Calls

class PeerData;

namespace Window {
class SessionController;
} // namespace Window

namespace Nano::Cord {

// Calls of nanoCord live in the main window: a stage above the chat,
// a card for the incoming ones and a line over the panel with the name.
// Returns false when the usual window of the call should be shown.
[[nodiscard]] bool TakeCall(not_null<Calls::Call*> call);
[[nodiscard]] bool TakeCall(not_null<Calls::GroupCall*> call);

// Opens the chat with the stage, false when there is no stage for the call.
bool ShowCall(not_null<Calls::Call*> call);
bool ShowCall(not_null<Calls::GroupCall*> call);

// Has zero height while there is no call in the chat.
[[nodiscard]] not_null<Ui::RpWidget*> CreateCallStage(
	not_null<QWidget*> parent,
	not_null<Window::SessionController*> controller,
	not_null<PeerData*> peer);

// The line over the panel with the name.
struct Voice {
	QString title;
	QString details;
	bool connected = false;
	bool muted = false;
};
[[nodiscard]] std::optional<Voice> CurrentVoice();
void ToggleVoiceMuted();
void HangUpVoice();
void ShowVoice();

} // namespace Nano::Cord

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

class PeerData;

namespace Window {
class SessionController;
} // namespace Window

namespace Nano::Cord {

enum class Icon {
	Plane,
	People,
	Call,
	Bookmark,
	Archive,
	Folder,
	Plus,
	Search,
	Mic,
	MicOff,
	Headphones,
	HeadphonesOff,
	Gear,
	Hash,
	News,
	Volume,
	Pin,
	Picture,
	Down,
	Camera,
	CameraOff,
	Screen,
	More,
	CallEnd,
	Signal,
};

void PaintIcon(QPainter &p, Icon icon, QRectF rect, QColor color);

// The column of servers: home, chat folders, groups and channels.
[[nodiscard]] not_null<Ui::RpWidget*> CreateServers(
	not_null<QWidget*> parent,
	not_null<Window::SessionController*> controller);

struct ChannelsActions {
	Fn<void()> search;
	Fn<void()> compose;
};

// Private messages, or what is inside of the chosen server.
[[nodiscard]] not_null<Ui::RpWidget*> CreateChannels(
	not_null<QWidget*> parent,
	not_null<Window::SessionController*> controller,
	ChannelsActions actions);

// The members of a group or a card of the profile on the right.
[[nodiscard]] not_null<Ui::RpWidget*> CreateInfo(
	not_null<QWidget*> parent,
	not_null<Window::SessionController*> controller,
	Fn<void()> showFull);

void PaintUserpic(QPainter &p, not_null<PeerData*> peer, QRect rect);

} // namespace Nano::Cord

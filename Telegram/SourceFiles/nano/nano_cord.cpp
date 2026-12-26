/*
This file is part of nanoGram,
an unofficial fork of Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "nano/nano_cord.h"

#include "nano/nano_appearance.h"
#include "nano/nano_cord_call.h"
#include "nano/nano_options.h"
#include "nano/nano_sections.h"

#include "api/api_chat_participants.h"
#include "apiwrap.h"
#include "base/timer.h"
#include "calls/calls_call.h"
#include "calls/group/calls_group_call.h"
#include "calls/calls_instance.h"
#include "core/application.h"
#include "core/core_settings.h"
#include "data/data_changes.h"
#include "data/data_channel.h"
#include "data/data_chat.h"
#include "data/data_chat_filters.h"
#include "data/data_folder.h"
#include "data/data_forum.h"
#include "data/data_forum_topic.h"
#include "data/data_peer_values.h"
#include "data/data_session.h"
#include "data/data_user.h"
#include "dialogs/dialogs_entry.h"
#include "dialogs/dialogs_indexed_list.h"
#include "dialogs/dialogs_main_list.h"
#include "dialogs/dialogs_row.h"
#include "base/unixtime.h"
#include "history/history.h"
#include "history/history_item.h"
#include "history/view/history_view_item_preview.h"
#include "info/info_controller.h"
#include "info/info_memento.h"
#include "lang/lang_keys.h"
#include "main/main_session.h"
#include "mtproto/mtp_instance.h"
#include "mtproto/facade.h"
#include "mainwindow.h"
#include "settings/sections/settings_calls.h"
#include "storage/storage_shared_media.h"
#include "ui/empty_userpic.h"
#include "ui/painter.h"
#include "ui/rp_widget.h"
#include "ui/userpic_view.h"
#include "ui/widgets/menu/menu_add_action_callback_factory.h"
#include "ui/widgets/popup_menu.h"
#include "window/window_peer_menu.h"
#include "window/window_session_controller.h"
#include "styles/style_basic.h"
#include "styles/style_chat.h"
#include "styles/style_dialogs.h"
#include "styles/style_menu_icons.h"
#include "styles/style_widgets.h"
#include "styles/style_window.h"

#include <QtGui/QWheelEvent>
#include <QtSvg/QSvgRenderer>

namespace Nano::Cord {
namespace {

constexpr auto kRefreshDelay = crl::time(120);
constexpr auto kOnlineRefresh = crl::time(3000);

[[nodiscard]] int Px(int value) {
	return style::ConvertScale(value);
}

struct Place {
	enum class Type {
		Home,
		Folder,
		Server,
	};
	Type type = Type::Home;
	FilterId filter = 0;
	PeerData *peer = nullptr;

	friend inline bool operator==(const Place &, const Place &) = default;
};

// Both columns of one window show the same place.
struct State {
	rpl::variable<Place> place;
	ChannelsActions actions;
	int channelsWidth = 0;
};

[[nodiscard]] std::shared_ptr<State> StateFor(
		not_null<Window::SessionController*> controller) {
	static auto all = base::flat_map<
		Window::SessionController*,
		std::weak_ptr<State>>();
	auto &weak = all[controller.get()];
	if (auto strong = weak.lock()) {
		return strong;
	}
	auto result = std::make_shared<State>();
	weak = result;
	return result;
}

[[nodiscard]] QColor Over(int alpha) {
	return QColor(0x97, 0x97, 0x9f, alpha);
}

[[nodiscard]] QColor Mix(QColor base, float64 part) {
	return QColor(
		int(base.red() + (0x97 - base.red()) * part),
		int(base.green() + (0x97 - base.green()) * part),
		int(base.blue() + (0x9f - base.blue()) * part));
}

[[nodiscard]] const char *IconBody(Icon icon) {
	switch (icon) {
	case Icon::Plane: return
		"<path d='M5.5 9.2 18.5 5.6 12.8 19' fill='none' stroke='#000'"
		" stroke-width='4.4' stroke-linecap='round' stroke-linejoin='round'/>";
	case Icon::People: return
		"<circle cx='9' cy='7.6' r='3.8'/><path d='M2 19.4c0-4 3-6.6 7-6.6s7 2.6 7"
		" 6.6c0 .6-.4 1-1 1H3c-.6 0-1-.4-1-1Z'/><path d='M14.6 11.3a3.8 3.8 0 0 0"
		" .8-7.1 3.6 3.6 0 1 1 1.200 7.100ZM17.900 20.400h3.100c.6 0 1-.4 1-1"
		" 0-3.400-2-5.800-5-6.400 1.400 1.600 2 3.800 2 6.400 0 .4-.4 1-1.100 1Z'/>";
	case Icon::Call: return
		"<path d='M7.300 3.200 4.400 4.300C3.200 4.800 2.500 6 2.700 7.300c1.300 7.300"
		" 6.700 12.700 14 14 1.300.2 2.500-.5 3-1.700l1.100-2.900c.3-.9-.1-1.900-.9-2.300"
		"l-3.300-1.700c-.8-.4-1.700-.2-2.300.5l-1 1.200c-2.200-1.100-3.900-2.800-5-5l1.200-1"
		"c.7-.6.9-1.500.5-2.300L9.600 4.100c-.4-.8-1.400-1.200-2.300-.9Z'/>";
	case Icon::Bookmark: return
		"<path d='M7 2.500h10c1.400 0 2.500 1.100 2.500 2.500v15.200c0 1-1.100 1.600-2 1"
		"L12 17.500l-5.500 3.700c-.9.6-2 0-2-1V5c0-1.400 1.100-2.500 2.500-2.500Z'/>";
	case Icon::Archive: return
		"<rect x='2.500' y='3.500' width='19' height='5' rx='1.500'/><path fill-rule="
		"'evenodd' d='M4 10h16v8c0 1.700-1.300 3-3 3H7c-1.700 0-3-1.300-3-3Zm5.500 2.500"
		"a1 1 0 0 0 0 2h5a1 1 0 0 0 0-2Z'/>";
	case Icon::Folder: return
		"<path d='M2.500 6.500c0-1.400 1.100-2.500 2.500-2.500h3.900c.8 0 1.500.4 2 1l1 1.500"
		"h7.100c1.400 0 2.500 1.100 2.500 2.500v8.500c0 1.400-1.100 2.500-2.500 2.500H5"
		"c-1.400 0-2.500-1.100-2.500-2.500Z'/>";
	case Icon::Plus: return
		"<path d='M12 4.500v15M4.500 12h15' fill='none' stroke='#000'"
		" stroke-width='2.300' stroke-linecap='round'/>";
	case Icon::Search: return
		"<path d='M10.500 4a6.500 6.500 0 1 0 0 13 6.500 6.500 0 0 0 0-13ZM15.300 15.300"
		" 20.500 20.500' fill='none' stroke='#000' stroke-width='2.400'"
		" stroke-linecap='round'/>";
	case Icon::Mic: return
		"<rect x='8' y='2' width='8' height='13' rx='4'/><path d='M4.800 10.500"
		"v.5a7.200 7.200 0 0 0 14.400 0v-.5M12 18.500V22M8.500 22h7' fill='none'"
		" stroke='#000' stroke-width='2' stroke-linecap='round'/>";
	case Icon::MicOff: return
		"<path d='M8 6a4 4 0 0 1 7.900-.9L8.300 12.700A4 4 0 0 1 8 11ZM16 9.500V11"
		"a4 4 0 0 1-5.400 3.700Z'/><path d='M4.800 10.500v.5c0 1.300.4 2.600 1 3.700M9 17.600"
		"A7.200 7.200 0 0 0 19.200 11v-.5M12 18.500V22M8.500 22h7M3 21 21 3' fill='none'"
		" stroke='#000' stroke-width='2' stroke-linecap='round'/>";
	case Icon::Headphones: return
		"<path d='M3.500 15v-2.500a8.500 8.500 0 0 1 17 0V15' fill='none' stroke='#000'"
		" stroke-width='2.200' stroke-linecap='round'/><rect x='2.400' y='13'"
		" width='6' height='8.500' rx='2.400'/><rect x='15.600' y='13' width='6'"
		" height='8.500' rx='2.400'/>";
	case Icon::HeadphonesOff: return
		"<path d='M3.500 15v-2.500a8.500 8.500 0 0 1 14-6.500M20.300 10.500c.2.700.2 1.300.2"
		" 2V15M3 21.500 21.500 3' fill='none' stroke='#000' stroke-width='2.200'"
		" stroke-linecap='round'/><path d='M2.400 15.400a2.400 2.400 0 0 1 2.400-2.400H6"
		"l2 1.500L2.900 19.400c-.3-.4-.5-.9-.5-1.400ZM15.600 15.400c0-1.300 1.100-2.400 2.400"
		"-2.400h1.200c1.300 0 2.400 1.100 2.400 2.400v3.700c0 1.300-1.100 2.400-2.400 2.400H18"
		"c-1.300 0-2.400-1.100-2.400-2.400Z'/>";
	case Icon::Gear: return
		"<path fill-rule='evenodd' d='M10.300 2h3.400l.6 2.700 1.700.7 2.400-1.500 2.400 2.400"
		"-1.500 2.400.7 1.700 2.700.6v3.400l-2.700.6-.7 1.700 1.500 2.400-2.400 2.400-2.400-1.500"
		"-1.700.7-.6 2.700h-3.400l-.6-2.700-1.700-.7-2.400 1.500-2.400-2.400 1.500-2.400-.7-1.700"
		"L1.300 14.400V11l2.700-.6.700-1.700-1.500-2.400 2.400-2.400L8 5.400l1.700-.7Zm1.700 6.700a4"
		" 4 0 1 0 0 8 4 4 0 0 0 0-8Z' stroke='#000' stroke-width='.8'"
		" stroke-linejoin='round'/>";
	case Icon::Hash: return
		"<path d='M9.500 3.500 7 20.500M17 3.500l-2.500 17M4.500 8.500h16M3.500 15.500h16'"
		" fill='none' stroke='#000' stroke-width='2.100' stroke-linecap='round'/>";
	case Icon::News: return
		"<path d='M3 9.500C3 8.700 3.700 8 4.500 8H8l9.400-4.700c.7-.3 1.600.2 1.600 1v14"
		"c0 .8-.9 1.300-1.600 1L12 17.200v1.300a2.500 2.500 0 0 1-5 0V16H4.500"
		"C3.700 16 3 15.300 3 14.500ZM20.500 9.200c1 .5 1.500 1.500 1.500 2.800s-.5 2.300-1.500"
		" 2.800Z'/>";
	case Icon::Volume: return
		"<path d='M12 4.200v15.600c0 .9-1 1.300-1.700.7L6 16.500H3.500c-.8 0-1.500-.7-1.500"
		"-1.500V9c0-.8.700-1.500 1.500-1.500H6l4.300-4c.7-.6 1.700-.2 1.700.7Z'/><path d="
		"'M15.200 8.700a4.500 4.500 0 0 1 0 6.600M17.800 5.500a8.800 8.800 0 0 1 0 13'"
		" fill='none' stroke='#000' stroke-width='2.100' stroke-linecap='round'/>";
	case Icon::Pin: return
		"<path d='M8 2.500h8c.8 0 1.200.9.700 1.500L15.500 5.500l.5 5 2.700 2.700c.6.6.2 1.800"
		"-.7 1.800H13v5l-1 2-1-2v-5H6c-.9 0-1.300-1.200-.7-1.800L8 10.500l.5-5L7.300 4"
		"c-.5-.6-.1-1.500.7-1.500Z'/>";
	case Icon::Picture: return
		"<path fill-rule='evenodd' d='M5 3h14c1.700 0 3 1.300 3 3v12c0 1.700-1.300 3-3 3"
		"H5c-1.700 0-3-1.300-3-3V6c0-1.700 1.300-3 3-3Zm3 3.500a2 2 0 1 0 0 4 2 2 0 0 0"
		" 0-4ZM5 18h14l-4.900-7-3.600 4.600L8.500 13Z'/>";
	case Icon::Down: return
		"<path d='M6 9.500l6 6 6-6' fill='none' stroke='#000' stroke-width='2.300'"
		" stroke-linecap='round' stroke-linejoin='round'/>";
	case Icon::Camera: return
		"<rect x='2' y='5.500' width='13.500' height='13' rx='3'/><path d='M17 10.200"
		"l3.600-2.500c.6-.4 1.400 0 1.400.7v7.200c0 .7-.8 1.100-1.400.7L17 13.800Z'/>";
	case Icon::CameraOff: return
		"<path d='M5 5.500h7.800L2 16.300V8.500c0-1.700 1.300-3 3-3ZM15.500 9v6.500c0 1.700"
		"-1.300 3-3 3H6Z'/><path d='M17 10.200l3.600-2.500c.6-.4 1.400 0 1.400.7v7.200"
		"c0 .7-.8 1.100-1.400.7L17 13.800Z'/><path d='M3 21 19.500 4.500' fill='none'"
		" stroke='#000' stroke-width='2' stroke-linecap='round'/>";
	case Icon::Screen: return
		"<path fill-rule='evenodd' d='M4.500 3.500h15c1.400 0 2.500 1.100 2.500 2.500v9"
		"c0 1.400-1.100 2.500-2.500 2.500H13v2h3.500a1 1 0 0 1 0 2h-9a1 1 0 0 1 0-2H11"
		"v-2H4.500C3.100 17.500 2 16.400 2 15V6c0-1.400 1.100-2.500 2.500-2.500ZM12 6"
		"l-3.800 3.800 1.400 1.400L11 9.800v4.700h2V9.800l1.400 1.400 1.400-1.400Z'/>";
	case Icon::More: return
		"<circle cx='5' cy='12' r='2.100'/><circle cx='12' cy='12' r='2.100'/>"
		"<circle cx='19' cy='12' r='2.100'/>";
	case Icon::CallEnd: return
		"<path d='M12 7.500c-4 0-7.400 1.300-9.700 3.600-.8.8-.9 2-.4 3l1 1.900c.4.8"
		" 1.300 1.200 2.200 1l2.900-.8c.8-.2 1.400-1 1.400-1.800v-1.900c1.700-.5 3.500-.5"
		" 5.200 0v1.900c0 .8.6 1.600 1.400 1.800l2.900.8c.9.2 1.800-.2 2.200-1l1-1.900"
		"c.5-1 .4-2.200-.4-3C19.400 8.800 16 7.500 12 7.500Z'/>";
	case Icon::Signal: return
		"<path d='M5 18.500a1.500 1.500 0 1 0 0 .100M4.500 11.500a8 8 0 0 1 8 8M4.500 5"
		"a14.500 14.500 0 0 1 14.500 14.500' fill='none' stroke='#000'"
		" stroke-width='2.600' stroke-linecap='round'/>";
	}
	Unexpected("Icon in Nano::Cord::IconBody.");
}

[[nodiscard]] QString OneLine(QString text, const style::font &font, int width) {
	text.replace('\n', ' ');
	return font->elided(text.left(160), width);
}

class Userpics final {
public:
	void paint(
			QPainter &p,
			not_null<PeerData*> peer,
			QRect rect,
			std::optional<int> radius) {
		auto &entry = _list[{ peer, rect.width() }];
		if (!entry.view.cloud && !entry.asked) {
			entry.view = peer->createUserpicView();
			entry.asked = true;
		}
		const auto ratio = style::DevicePixelRatio();
		const auto key = peer->userpicUniqueKey(entry.view);
		const auto size = rect.width() * ratio;
		if (entry.key != key
			|| entry.image.width() != size
			|| entry.radius != radius) {
			entry.key = key;
			entry.radius = radius;
			entry.image = PeerData::GenerateUserpicImage(
				peer,
				entry.view,
				size,
				radius ? (*radius * ratio) : std::optional<int>());
			entry.image.setDevicePixelRatio(ratio);
		}
		p.drawImage(rect.topLeft(), entry.image);
	}

private:
	struct Entry {
		Ui::PeerUserpicView view;
		InMemoryKey key;
		std::optional<int> radius;
		QImage image;
		bool asked = false;
	};
	base::flat_map<std::pair<not_null<PeerData*>, int>, Entry> _list;

};

void PaintBadge(
		QPainter &p,
		int count,
		int right,
		int middle,
		QColor border = QColor(0, 0, 0, 0)) {
	auto hq = PainterHighQualityEnabler(p);
	const auto text = (count > 999)
		? u"999+"_q
		: QString::number(count);
	const auto font = style::font(Px(11), style::FontFlag::Bold, 0);
	const auto height = Px(16);
	const auto width = std::max(font->width(text) + Px(9), height);
	const auto rect = QRect(right - width, middle - height / 2, width, height);
	p.setPen(Qt::NoPen);
	if (border.alpha()) {
		const auto skip = Px(3);
		p.setBrush(border);
		p.drawRoundedRect(
			rect.marginsAdded({ skip, skip, skip, skip }),
			height / 2. + skip,
			height / 2. + skip);
	}
	p.setBrush(CordPalette().danger);
	p.drawRoundedRect(rect, height / 2., height / 2.);
	p.setPen(Qt::white);
	p.setFont(font);
	p.drawText(rect, int(Qt::AlignCenter), text);
}

void PaintOnline(QPainter &p, QRect userpic, bool online, QColor border) {
	auto hq = PainterHighQualityEnabler(p);
	const auto size = std::max(userpic.width() / 3.2, Px(10) * 1.);
	const auto skip = Px(3) * 1.;
	const auto rect = QRectF(
		userpic.x() + userpic.width() - size + Px(1),
		userpic.y() + userpic.height() - size + Px(1),
		size,
		size);
	p.setPen(Qt::NoPen);
	p.setBrush(border);
	p.drawEllipse(rect.marginsAdded({ skip, skip, skip, skip }));
	const auto c = CordPalette();
	p.setBrush(online ? c.online : c.muted);
	p.drawEllipse(rect);
	if (!online) {
		const auto hole = size / 4.;
		p.setBrush(border);
		p.drawEllipse(rect.marginsRemoved({ hole, hole, hole, hole }));
	}
}

[[nodiscard]] bool Online(not_null<PeerData*> peer) {
	const auto user = peer->asUser();
	return user
		&& (user->isBot()
			|| Data::OnlineTextActive(user, base::unixtime::now()));
}

[[nodiscard]] bool HasUnread(const Dialogs::BadgesState &state) {
	return state.unread && !state.unreadMuted;
}

// A quarter of the panel is in the column of servers, the rest is near.
constexpr auto kPanelHeight = 56;
constexpr auto kPanelSkip = 8;

// Grows over the panel while a call goes on.
constexpr auto kVoiceHeight = 52;

[[nodiscard]] int VoiceHeight() {
	return CurrentVoice() ? Px(kVoiceHeight) : 0;
}

[[nodiscard]] QRect PanelRect(int fullWidth, int height) {
	return QRect(
		Px(kPanelSkip),
		height - Px(kPanelSkip) - Px(kPanelHeight),
		fullWidth - 2 * Px(kPanelSkip),
		Px(kPanelHeight));
}

class Base : public Ui::RpWidget {
public:
	Base(QWidget *parent, not_null<Window::SessionController*> controller)
	: RpWidget(parent)
	, _controller(controller)
	, _state(StateFor(controller))
	, _refresh([=] { refresh(); })
	, _online([=] { update(); })
	, _second([=] { update(); }) {
		setMouseTracking(true);
		setAttribute(Qt::WA_OpaquePaintEvent);

		const auto session = &controller->session();
		const auto later = [=] {
			if (!_refresh.isActive()) {
				_refresh.callOnce(kRefreshDelay);
			}
		};
		using Flag = Data::PeerUpdate::Flag;
		rpl::merge(
			session->data().chatsListChanges() | rpl::to_empty,
			session->data().chatsListLoadedEvents() | rpl::to_empty,
			session->data().chatListEntryRefreshes() | rpl::to_empty,
			session->data().unreadBadgeChanges(),
			session->data().chatsFilters().changed(),
			session->changes().peerUpdates(
				Flag::Name | Flag::Photo | Flag::OnlineStatus | Flag::GroupCall
			) | rpl::to_empty,
			session->changes().historyUpdates(
				Data::HistoryUpdate::Flag::UnreadView
			) | rpl::to_empty
		) | rpl::on_next(later, lifetime());
		session->downloaderTaskFinished() | rpl::on_next([=] {
			update();
		}, lifetime());
		style::PaletteChanged() | rpl::on_next([=] {
			update();
		}, lifetime());
		_state->place.changes() | rpl::on_next([=] {
			_scroll = 0;
			refresh();
		}, lifetime());
		controller->activeChatValue() | rpl::on_next([=](Dialogs::Key key) {
			_active = key;
			update();
		}, lifetime());
		_online.callEach(kOnlineRefresh);
		Core::App().calls().currentCallValue(
		) | rpl::on_next([=](Calls::Call *call) {
			_callLifetime.destroy();
			if (call) {
				rpl::merge(
					call->stateValue() | rpl::to_empty,
					call->mutedValue() | rpl::to_empty
				) | rpl::on_next([=] {
					_refresh.callOnce(0);
				}, _callLifetime);
			}
			voiceChanged();
		}, lifetime());
		Core::App().calls().currentGroupCallValue(
		) | rpl::on_next([=](Calls::GroupCall *call) {
			_groupLifetime.destroy();
			if (call) {
				rpl::merge(
					call->stateValue() | rpl::to_empty,
					call->mutedValue() | rpl::to_empty
				) | rpl::on_next([=] {
					_refresh.callOnce(0);
				}, _groupLifetime);
			}
			voiceChanged();
		}, lifetime());
	}

protected:
	virtual void refresh() = 0;
	[[nodiscard]] virtual int contentHeight() const = 0;
	[[nodiscard]] virtual QRect scrollArea() const = 0;

	void wheelEvent(QWheelEvent *e) override {
		const auto delta = e->pixelDelta().isNull()
			? (e->angleDelta().y() / 2)
			: e->pixelDelta().y();
		setScroll(_scroll - delta);
		e->accept();
	}

	void setScroll(int value) {
		const auto max = std::max(contentHeight() - scrollArea().height(), 0);
		value = std::clamp(value, 0, max);
		if (_scroll != value) {
			_scroll = value;
			update();
			scrolled();
		}
	}
	virtual void scrolled() {
	}

	void showMenu(Dialogs::Key key, QPoint global) {
		_menu = base::make_unique_q<Ui::PopupMenu>(
			this,
			st::popupMenuExpandedSeparator);
		Window::FillDialogsEntryMenu(
			_controller,
			Dialogs::EntryState{
				.key = key,
				.section = Dialogs::EntryState::Section::ContextMenu,
			},
			Ui::Menu::CreateAddActionCallback(_menu));
		if (_menu->empty()) {
			_menu = nullptr;
		} else {
			_menu->popup(global);
		}
	}

	const not_null<Window::SessionController*> _controller;
	const std::shared_ptr<State> _state;
	Dialogs::Key _active;
	Userpics _userpics;
	base::unique_qptr<Ui::PopupMenu> _menu;
	int _scroll = 0;

private:
	base::Timer _refresh;
	base::Timer _online;
	base::Timer _second;
	rpl::lifetime _callLifetime;
	rpl::lifetime _groupLifetime;

	void voiceChanged() {
		if (Core::App().calls().currentCall()
			|| Core::App().calls().currentGroupCall()) {
			_second.callEach(crl::time(500));
		} else {
			_second.cancel();
		}
		_refresh.callOnce(0);
	}

};

class Servers final : public Base {
public:
	Servers(QWidget *parent, not_null<Window::SessionController*> controller)
	: Base(parent, controller)
	, _title(controller->widget().get())
	, _label(controller->widget().get()) {
		_label.setAttribute(Qt::WA_TransparentForMouseEvents);
		_label.hide();
		_label.paintRequest() | rpl::on_next([=] {
			auto p = QPainter(&_label);
			auto hq = PainterHighQualityEnabler(p);
			const auto c = CordPalette();
			const auto left = Px(6);
			auto path = QPainterPath();
			path.addRoundedRect(
				QRectF(_label.rect()).adjusted(left, .5, -.5, -.5),
				Px(8),
				Px(8));
			auto arrow = QPainterPath();
			const auto middle = _label.height() / 2.;
			arrow.moveTo(0, middle);
			arrow.lineTo(left + 1, middle - Px(6));
			arrow.lineTo(left + 1, middle + Px(6));
			arrow.closeSubpath();
			p.setPen(Qt::NoPen);
			p.setBrush(c.highest);
			p.drawPath(path.united(arrow));
			p.setPen(c.strong);
			p.setFont(st::semiboldFont);
			p.drawText(
				_label.rect().adjusted(left + Px(12), 0, -Px(12), 0),
				int(Qt::AlignLeft | Qt::AlignVCenter),
				_labelText);
		}, _label.lifetime());

		controller->activeChatValue() | rpl::on_next([=](Dialogs::Key key) {
			const auto peer = key.peer();
			if (!peer) {
				return;
			} else if (_state->place.current().type == Place::Type::Folder) {
				return; // chats of a folder are opened from its own list
			} else if (peer->isUser()) {
				_state->place = Place();
			} else {
				_state->place = Place{ Place::Type::Server, 0, peer };
			}
		}, lifetime());
		setupTitle();
		refresh();
	}

private:
	enum class Kind {
		Home,
		Separator,
		Folder,
		Server,
		Add,
		Search,
	};
	struct Item {
		Kind kind = Kind::Home;
		FilterId filter = 0;
		History *history = nullptr;
		QString name;
		int count = 0;
		bool unread = false;
	};

	[[nodiscard]] int itemHeight(const Item &item) const {
		return (item.kind == Kind::Separator) ? Px(9) : Px(48);
	}
	[[nodiscard]] QRect scrollArea() const override {
		return QRect(
			0,
			0,
			width(),
			height()
				- Px(kPanelHeight)
				- 2 * Px(kPanelSkip)
				- VoiceHeight());
	}
	[[nodiscard]] int contentHeight() const override {
		auto result = Px(8);
		for (const auto &item : _items) {
			result += itemHeight(item);
		}
		return result;
	}

	void refresh() override {
		const auto data = &_controller->session().data();
		_items.clear();

		auto home = Item{ .name = Text("Личные сообщения", "Direct Messages") };
		for (const auto &row : data->chatsList()->indexed()->all()) {
			const auto history = row->history();
			if (history && history->peer->isUser()) {
				const auto state = history->chatListBadgesState();
				if (HasUnread(state)) {
					home.count += std::max(state.unreadCounter, 1);
				}
			}
		}
		_items.push_back(home);
		_items.push_back({ .kind = Kind::Separator });
		for (const auto &filter : data->chatsFilters().list()) {
			if (!filter.id()) {
				continue;
			}
			const auto list = data->chatsFilters().chatsList(filter.id());
			const auto state = list->unreadState();
			_items.push_back({
				.kind = Kind::Folder,
				.filter = filter.id(),
				.name = filter.title().text.text,
				.unread = (state.chats > state.chatsMuted),
			});
		}
		for (const auto &row : data->chatsList()->indexed()->all()) {
			const auto history = row->history();
			if (!history || history->peer->isUser()) {
				continue;
			}
			const auto state = history->chatListBadgesState();
			_items.push_back({
				.kind = Kind::Server,
				.history = history,
				.name = history->peer->name(),
				.count = (state.mention
					? std::max(state.unreadCounter, 1)
					: 0),
				.unread = state.unread,
			});
		}
		_items.push_back({ .kind = Kind::Separator });
		_items.push_back({
			.kind = Kind::Add,
			.name = Text("Новый чат", "New chat"),
		});
		_items.push_back({
			.kind = Kind::Search,
			.name = Text("Поиск", "Search"),
		});
		setScroll(_scroll);
		update();
	}

	[[nodiscard]] bool selected(const Item &item) const {
		const auto &place = _state->place.current();
		switch (item.kind) {
		case Kind::Home: return (place.type == Place::Type::Home);
		case Kind::Folder:
			return (place.type == Place::Type::Folder)
				&& (place.filter == item.filter);
		case Kind::Server:
			return (place.type == Place::Type::Server)
				&& (place.peer == item.history->peer);
		}
		return false;
	}

	void paintEvent(QPaintEvent *e) override {
		auto p = QPainter(this);
		const auto c = CordPalette();
		p.fillRect(e->rect(), c.lowest);
		p.setClipRect(scrollArea());
		auto top = Px(4) - _scroll;
		for (auto i = 0; i != int(_items.size()); ++i) {
			const auto height = itemHeight(_items[i]);
			if (top + height > 0 && top < scrollArea().height()) {
				paintItem(p, _items[i], top, height, i == _over);
			}
			top += height;
		}
		p.setClipping(false);
		PaintPanelBackground(p, rect(), 0);
		const auto panel = PanelRect(width() + Px(300), height());
		const auto self = _controller->session().user();
		const auto size = Px(32);
		const auto userpic = QRect(
			panel.x() + Px(8),
			panel.y() + (panel.height() - size) / 2,
			size,
			size);
		_userpics.paint(p, self, userpic, std::nullopt);
		PaintOnline(p, userpic, true, PanelColor());
		PaintPanelText(
			p,
			_controller,
			Px(kPanelSkip + 8 + 32 + 10),
			panel.y(),
			Px(72 + 180));
		PaintVoice(
			p,
			Px(kPanelSkip + 10),
			panel.y(),
			voiceRight(_state->channelsWidth));
	}

	void paintItem(
			QPainter &p,
			const Item &item,
			int top,
			int height,
			bool over) {
		auto hq = PainterHighQualityEnabler(p);
		const auto c = CordPalette();
		if (item.kind == Kind::Separator) {
			const auto line = Px(32);
			p.fillRect(
				QRect((width() - line) / 2, top + height / 2, line, 1),
				Over(60));
			return;
		}
		const auto size = Px(40);
		const auto radius = Px(12);
		const auto rect = QRect(
			(width() - size) / 2,
			top + (height - size) / 2,
			size,
			size);
		const auto active = selected(item);
		const auto bright = active || over;
		p.setPen(Qt::NoPen);
		if (item.kind == Kind::Server) {
			_userpics.paint(p, item.history->peer, rect, radius);
		} else {
			const auto special = (item.kind == Kind::Home) || bright;
			p.setBrush(special
				? (item.kind == Kind::Add || item.kind == Kind::Search)
					? c.online
					: c.accent
				: Mix(c.lowest, .13));
			p.drawRoundedRect(rect, radius, radius);
			const auto icon = Px(item.kind == Kind::Home ? 24 : 20);
			PaintIcon(
				p,
				(item.kind == Kind::Home)
					? Icon::Plane
					: (item.kind == Kind::Folder)
					? Icon::Folder
					: (item.kind == Kind::Add)
					? Icon::Plus
					: Icon::Search,
				QRectF(
					rect.x() + (size - icon) / 2.,
					rect.y() + (size - icon) / 2.,
					icon,
					icon),
				special ? QColor(255, 255, 255) : c.subtle);
		}
		if (item.count > 0) {
			PaintBadge(
				p,
				item.count,
				rect.x() + size + Px(4),
				rect.y() + size - Px(4),
				c.lowest);
		}
		const auto pill = active
			? Px(40)
			: over
			? Px(20)
			: (item.unread || item.count)
			? Px(8)
			: 0;
		if (pill && item.kind != Kind::Add && item.kind != Kind::Search) {
			p.setPen(Qt::NoPen);
			p.setBrush(c.strong);
			p.drawRoundedRect(
				QRectF(
					-Px(4),
					top + (height - pill) / 2.,
					Px(8),
					pill),
				Px(4),
				Px(4));
		}
	}

	[[nodiscard]] int itemTop(int index) const {
		auto top = Px(4) - _scroll;
		for (auto i = 0; i != index; ++i) {
			top += itemHeight(_items[i]);
		}
		return top;
	}
	[[nodiscard]] int itemAt(QPoint point) const {
		if (!scrollArea().contains(point)) {
			return -1;
		}
		auto top = Px(4) - _scroll;
		for (auto i = 0; i != int(_items.size()); ++i) {
			const auto height = itemHeight(_items[i]);
			if (point.y() >= top && point.y() < top + height) {
				return (_items[i].kind == Kind::Separator) ? -1 : i;
			}
			top += height;
		}
		return -1;
	}

	void setOver(int index) {
		if (_over == index) {
			return;
		}
		_over = index;
		setCursor(index >= 0 ? style::cur_pointer : style::cur_default);
		update();
		if (index < 0) {
			_label.hide();
			return;
		}
		_labelText = st::semiboldFont->elided(_items[index].name, Px(240));
		_label.resize(
			st::semiboldFont->width(_labelText) + Px(6 + 24),
			Px(36));
		const auto middle = itemTop(index) + itemHeight(_items[index]) / 2;
		_label.move(mapTo(
			_controller->widget(),
			QPoint(width() - Px(6), middle - _label.height() / 2)));
		_label.show();
		_label.raise();
		_label.update();
	}
	// the name of the opened chat in the middle of the window title
	void setupTitle() {
		_title.setAttribute(Qt::WA_TransparentForMouseEvents);
		const auto place = [=] {
			const auto window = _controller->widget();
			const auto body = window->bodyWidget();
			const auto top = body->mapTo(window, QPoint());
			const auto height = std::min(
				st::defaultWindowTitle.height,
				top.y());
			_title.setGeometry(
				top.x(),
				top.y() - height,
				body->width(),
				height);
			_title.setVisible(height > 0);
			_title.raise();
		};
		_controller->widget()->sizeValue() | rpl::on_next([=] {
			crl::on_main(&_title, place);
		}, _title.lifetime());
		_controller->activeChatValue() | rpl::on_next([=] {
			_title.update();
		}, _title.lifetime());
		_title.paintRequest() | rpl::on_next([=] {
			const auto peer = _active ? _active.peer() : nullptr;
			auto p = QPainter(&_title);
			auto hq = PainterHighQualityEnabler(p);
			const auto topic = _active.topic();
			const auto &font = st::semiboldFont;
			const auto name = font->elided(
				(topic
					? topic->title()
					: !peer
					? u"nanoCord"_q
					: peer->isSelf()
					? tr::lng_saved_messages(tr::now)
					: peer->name()),
				_title.width() / 2);
			const auto size = peer ? Px(16) : 0;
			const auto skip = peer ? Px(8) : 0;
			const auto left = (_title.width()
				- size
				- skip
				- font->width(name)) / 2;
			if (peer) {
				_userpics.paint(
					p,
					peer,
					QRect(left, (_title.height() - size) / 2, size, size),
					peer->isUser() ? std::optional<int>() : Px(5));
			}
			p.setPen(CordPalette().strong);
			p.setFont(font);
			p.drawText(
				QRect(
					left + size + skip,
					0,
					_title.width(),
					_title.height()),
				int(Qt::AlignLeft | Qt::AlignVCenter),
				name);
		}, _title.lifetime());
		place();
		_title.show();
	}

	void scrolled() override {
		setOver(-1);
	}

	void mouseMoveEvent(QMouseEvent *e) override {
		setOver(itemAt(e->pos()));
	}
	void leaveEventHook(QEvent *e) override {
		setOver(-1);
		return RpWidget::leaveEventHook(e);
	}
	void hideEvent(QHideEvent *e) override {
		_label.hide();
	}
	void mousePressEvent(QMouseEvent *e) override {
		if (e->button() != Qt::LeftButton) {
			return;
		} else if (PanelRect(width() + Px(300), height()).contains(e->pos())) {
			_controller->widget()->showMainMenu();
			return;
		}
		const auto index = itemAt(e->pos());
		if (index < 0) {
			return;
		}
		const auto item = _items[index];
		switch (item.kind) {
		case Kind::Home: _state->place = Place(); break;
		case Kind::Folder:
			_state->place = Place{ Place::Type::Folder, item.filter };
			break;
		case Kind::Server: {
			const auto peer = item.history->peer;
			_state->place = Place{ Place::Type::Server, 0, peer };
			if (!peer->isForum()) {
				_controller->showPeerHistory(peer);
			}
		} break;
		case Kind::Add:
			if (const auto compose = _state->actions.compose) {
				compose();
			}
			break;
		case Kind::Search:
			if (const auto search = _state->actions.search) {
				search();
			}
			break;
		}
	}
	void contextMenuEvent(QContextMenuEvent *e) override {
		const auto index = itemAt(e->pos());
		if (index >= 0 && _items[index].kind == Kind::Server) {
			showMenu(_items[index].history, e->globalPos());
		}
	}

	[[nodiscard]] static QColor PanelColor() {
		return CordPalette().chat;
	}

public:
	// painted by both columns, every one shows its own part
	static void PaintPanelText(
			QPainter &p,
			not_null<Window::SessionController*> controller,
			int left,
			int top,
			int right) {
		const auto c = CordPalette();
		const auto &font = st::semiboldFont;
		const auto smaller = style::font(Px(12), 0, 0);
		const auto connected = (controller->session().mtp().dcstate()
			== MTP::ConnectedState);
		auto y = top
			+ (Px(kPanelHeight) - font->height - smaller->height) / 2;
		p.setPen(c.strong);
		p.setFont(font);
		p.drawText(
			left,
			y + font->ascent,
			font->elided(
				controller->session().user()->firstName,
				right - left));
		y += font->height;
		p.setPen(c.muted);
		p.setFont(smaller);
		p.drawText(
			left,
			y + smaller->ascent,
			smaller->elided(
				(connected
					? Text("В сети", "Online")
					: Text("Подключение...", "Connecting...")),
				right - left));
	}

	[[nodiscard]] static int voiceRight(int channels) {
		return Px(72) + channels - Px(kPanelSkip + 8 + 32 + 6);
	}

	static void PaintPanelBackground(QPainter &p, QRect rect, int left) {
		auto hq = PainterHighQualityEnabler(p);
		// the panel goes over the edge of the column
		const auto voice = VoiceHeight();
		const auto panel = (left
			? QRect(
				-left,
				PanelRect(1, rect.height()).y(),
				left + rect.width() - Px(kPanelSkip),
				Px(kPanelHeight))
			: PanelRect(rect.width() + Px(300), rect.height())
		).marginsAdded({ 0, voice, 0, 0 });
		p.setPen(QPen(Over(36), 1.));
		p.setBrush(PanelColor());
		p.drawRoundedRect(
			QRectF(panel).adjusted(.5, .5, -.5, -.5),
			Px(8),
			Px(8));
		if (voice) {
			p.fillRect(
				panel.x() + 1,
				panel.y() + voice,
				panel.width() - 2,
				1,
				Over(36));
		}
	}

	// also painted by both columns
	static void PaintVoice(QPainter &p, int left, int panelTop, int right) {
		const auto voice = CurrentVoice();
		if (!voice) {
			return;
		}
		const auto c = CordPalette();
		const auto &font = st::semiboldFont;
		const auto smaller = style::font(Px(12), 0, 0);
		const auto top = panelTop - VoiceHeight();
		const auto color = voice->connected ? c.online : QColor(0xf0, 0xb2, 0x32);
		const auto icon = Px(18);
		auto y = top + (Px(kVoiceHeight) - font->height - smaller->height) / 2;
		PaintIcon(
			p,
			Icon::Signal,
			QRectF(left, y + (font->height - icon) / 2., icon, icon),
			color);
		const auto text = left + icon + Px(6);
		p.setPen(color);
		p.setFont(font);
		p.drawText(
			text,
			y + font->ascent,
			font->elided(voice->title, right - text));
		y += font->height;
		p.setPen(c.muted);
		p.setFont(smaller);
		p.drawText(
			left,
			y + smaller->ascent,
			smaller->elided(voice->details, right - left));
	}

private:
	Ui::RpWidget _title;
	Ui::RpWidget _label;
	QString _labelText;
	std::vector<Item> _items;
	int _over = -1;

};

class Channels final : public Base {
public:
	Channels(
		QWidget *parent,
		not_null<Window::SessionController*> controller,
		ChannelsActions actions)
	: Base(parent, controller) {
		_state->actions = std::move(actions);
		widthValue() | rpl::on_next([=](int width) {
			_state->channelsWidth = width;
		}, lifetime());
		refresh();
	}

private:
	enum class Kind {
		Button,
		Title,
		Chat,
		Channel,
	};
	struct Item {
		Kind kind = Kind::Button;
		Icon icon = Icon::Hash;
		QString text;
		QString status;
		QString right;
		Dialogs::Key key;
		int count = 0;
		bool bright = false;
		bool active = false;
		Fn<void()> click;
	};
	enum class Panel {
		None,
		Mic,
		Sound,
		Settings,
		HangUp,
		Voice,
	};

	[[nodiscard]] int itemHeight(const Item &item) const {
		switch (item.kind) {
		case Kind::Button: return Px(40);
		case Kind::Title: return Px(36);
		case Kind::Chat: return Px(44);
		case Kind::Channel: return Px(34);
		}
		Unexpected("Kind in Channels::itemHeight.");
	}
	[[nodiscard]] QRect header() const {
		return QRect(0, 0, width(), Px(48));
	}
	[[nodiscard]] QRect scrollArea() const override {
		const auto top = header().height() + 1;
		return QRect(
			0,
			top,
			width(),
			height()
				- top
				- Px(kPanelHeight)
				- 2 * Px(kPanelSkip)
				- VoiceHeight());
	}
	[[nodiscard]] int contentHeight() const override {
		auto result = Px(16);
		for (const auto &item : _items) {
			result += itemHeight(item);
		}
		return result;
	}

	void refresh() override {
		_items.clear();
		const auto &place = _state->place.current();
		switch (place.type) {
		case Place::Type::Home: fillHome(); break;
		case Place::Type::Folder: fillFolder(place.filter); break;
		case Place::Type::Server: fillServer(place.peer); break;
		}
		setScroll(_scroll);
		update();
	}

	void addChat(not_null<History*> history) {
		const auto peer = history->peer;
		const auto state = history->chatListBadgesState();
		auto status = QString();
		if (!StreamerMode()) {
			if (const auto item = history->chatListMessage()) {
				status = item->toPreview({
					.hideSender = peer->isUser() && !item->out(),
					.generateImages = false,
				}).text.text;
			}
		}
		_items.push_back({
			.kind = Kind::Chat,
			.text = peer->isSelf()
				? tr::lng_saved_messages(tr::now)
				: peer->name(),
			.status = status,
			.key = history,
			.count = (state.unread && !state.unreadMuted)
				? std::max(state.unreadCounter, 1)
				: 0,
			.bright = state.unread,
			.click = [=] { _controller->showPeerHistory(history); },
		});
	}

	void fillHome() {
		const auto data = &_controller->session().data();
		const auto button = [&](Icon icon, QString text, Fn<void()> click) {
			_items.push_back({
				.kind = Kind::Button,
				.icon = icon,
				.text = text,
				.click = std::move(click),
			});
		};
		button(Icon::People, Text("Контакты", "Contacts"), [=] {
			ShowContactsSection(_controller);
		});
		button(Icon::Call, Text("Звонки", "Calls"), [=] {
			ShowCallsSection(_controller);
		});
		const auto self = _controller->session().user();
		button(Icon::Bookmark, tr::lng_saved_messages(tr::now), [=] {
			_controller->showPeerHistory(self);
		});
		_items.back().key = data->history(self);
		if (const auto folder = data->folderLoaded(Data::Folder::kId)) {
			if (!folder->chatsList()->empty()) {
				button(Icon::Archive, Text("Архив", "Archive"), [=] {
					_controller->openFolder(folder);
				});
			}
		}
		title(Text("Личные сообщения", "Direct Messages"));
		for (const auto &row : data->chatsList()->indexed()->all()) {
			const auto history = row->history();
			if (history
				&& history->peer->isUser()
				&& !history->peer->isSelf()) {
				addChat(history);
			}
		}
	}

	void fillFolder(FilterId id) {
		const auto data = &_controller->session().data();
		const auto list = data->chatsFilters().chatsList(id);
		title(Text("Чаты", "Chats"));
		for (const auto &row : list->indexed()->all()) {
			if (const auto history = row->history()) {
				addChat(history);
			}
		}
	}

	void title(QString text) {
		_items.push_back({ .kind = Kind::Title, .text = text });
	}

	void channel(Item item) {
		item.kind = Kind::Channel;
		_items.push_back(std::move(item));
	}

	void fillServer(not_null<PeerData*> peer) {
		const auto data = &_controller->session().data();
		const auto section = [=](Info::Section type) {
			_controller->showSection(
				std::make_shared<Info::Memento>(peer, type));
		};
		const auto broadcast = peer->isBroadcast();
		if (!broadcast) {
			const auto chat = peer->asChat();
			const auto group = peer->asChannel();
			const auto count = chat
				? chat->count
				: group
				? group->membersCount()
				: 0;
			channel({
				.icon = Icon::People,
				.text = Text("Участники", "Members"),
				.right = count ? QString::number(count) : QString(),
				.click = [=] { section(Info::Section::Type::Members); },
			});
		}
		channel({
			.icon = Icon::Picture,
			.text = Text("Фото и видео", "Media"),
			.click = [=] {
				section(Info::Section(Storage::SharedMediaType::PhotoVideo));
			},
		});

		title(peer->isForum()
			? Text("Темы", "Topics")
			: Text("Текстовые каналы", "Text channels"));
		if (const auto forum = peer->forum()) {
			forum->preloadTopics();
			if (_forum != forum) {
				_forum = forum;
				_forumLifetime.destroy();
				forum->chatsListChanges() | rpl::on_next([=] {
					crl::on_main(this, [=] { refresh(); });
				}, _forumLifetime);
				forum->destroyed() | rpl::on_next([=] {
					_forum = nullptr;
				}, _forumLifetime);
			}
			for (const auto &row : forum->topicsList()->indexed()->all()) {
				const auto topic = row->topic();
				if (!topic) {
					continue;
				}
				const auto state = topic->chatListBadgesState();
				channel({
					.text = topic->title(),
					.key = topic,
					.count = (state.unread && !state.unreadMuted)
						? std::max(state.unreadCounter, 1)
						: 0,
					.bright = state.unread,
					.click = [=] { _controller->showThread(topic); },
				});
			}
		} else {
			const auto history = data->history(peer);
			const auto state = history->chatListBadgesState();
			channel({
				.icon = broadcast ? Icon::News : Icon::Hash,
				.text = broadcast
					? Text("новости", "news")
					: Text("общий", "general"),
				.key = history,
				.count = (state.unread && !state.unreadMuted)
					? std::max(state.unreadCounter, 1)
					: 0,
				.bright = state.unread,
				.click = [=] { _controller->showPeerHistory(peer); },
			});
			const auto channelPeer = peer->asChannel();
			const auto linked = channelPeer
				? channelPeer->discussionLink()
				: nullptr;
			if (linked) {
				channel({
					.icon = broadcast ? Icon::Hash : Icon::News,
					.text = broadcast
						? Text("обсуждение", "discussion")
						: Text("новости", "news"),
					.click = [=] { _controller->showPeerHistory(linked); },
				});
			}
		}
		if (peer->groupCall()) {
			title(Text("Голосовые каналы", "Voice channels"));
			channel({
				.icon = Icon::Volume,
				.text = Text("Видеочат", "Video chat"),
				.bright = true,
				.click = [=] { _controller->startOrJoinGroupCall(peer); },
			});
		}
	}

	[[nodiscard]] bool active(const Item &item) const {
		if (!item.key || !_active) {
			return false;
		}
		return (item.key == _active)
			|| (item.key.history() && item.key.history() == _active.history());
	}

	void paintEvent(QPaintEvent *e) override {
		auto p = QPainter(this);
		const auto c = CordPalette();
		p.fillRect(e->rect(), c.lower);
		const auto area = scrollArea();
		p.setClipRect(area);
		auto top = area.y() + Px(8) - _scroll;
		for (auto i = 0; i != int(_items.size()); ++i) {
			const auto height = itemHeight(_items[i]);
			if (top + height > area.y() && top < area.y() + area.height()) {
				paintItem(p, _items[i], top, height, i == _over);
			}
			top += height;
		}
		p.setClipping(false);
		paintHeader(p);
		paintPanel(p);
		p.fillRect(0, 0, 1, PanelRect(1, height()).y(), Over(31));
	}

	void paintHeader(QPainter &p) {
		auto hq = PainterHighQualityEnabler(p);
		const auto c = CordPalette();
		const auto rect = header();
		p.fillRect(0, rect.height(), width(), 1, Over(31));
		const auto &place = _state->place.current();
		if (place.type == Place::Type::Home) {
			const auto button = rect.marginsRemoved(
				{ Px(8), Px(8), Px(8), Px(8) });
			p.setPen(Qt::NoPen);
			p.setBrush(Over(_headerOver ? 56 : 36));
			p.drawRoundedRect(button, Px(8), Px(8));
			p.setPen(c.strong);
			p.setFont(st::semiboldFont);
			p.drawText(
				button,
				int(Qt::AlignCenter),
				st::semiboldFont->elided(
					Text("Найти или начать беседу", "Find or start a conversation"),
					button.width() - Px(16)));
			return;
		}
		auto name = place.peer ? place.peer->name() : QString();
		if (place.type == Place::Type::Folder) {
			const auto &list = _controller->session().data().chatsFilters().list();
			const auto i = ranges::find(list, place.filter, &Data::ChatFilter::id);
			if (i != end(list)) {
				name = i->title().text.text;
			}
		}
		if (_headerOver && place.peer) {
			p.fillRect(QRect(1, 0, width() - 1, rect.height()), Over(20));
		}
		const auto font = style::font(Px(15), style::FontFlag::Bold, 0);
		p.setPen(c.strong);
		p.setFont(font);
		p.drawText(
			rect.adjusted(Px(16), 0, -Px(44), 0),
			int(Qt::AlignLeft | Qt::AlignVCenter),
			font->elided(name, width() - Px(64)));
		if (place.peer) {
			const auto size = Px(18);
			PaintIcon(
				p,
				Icon::Down,
				QRectF(
					width() - Px(16) - size,
					(rect.height() - size) / 2.,
					size,
					size),
				c.strong);
		}
	}

	void paintItem(
			QPainter &p,
			const Item &item,
			int top,
			int height,
			bool over) {
		auto hq = PainterHighQualityEnabler(p);
		const auto c = CordPalette();
		const auto rect = QRect(
			Px(8),
			top + 1,
			width() - 2 * Px(8),
			height - 2);
		if (item.kind == Kind::Title) {
			p.setPen(c.muted);
			p.setFont(st::semiboldFont);
			p.drawText(
				rect.adjusted(Px(8), Px(10), -Px(28), 0),
				int(Qt::AlignLeft | Qt::AlignVCenter),
				item.text);
			return;
		}
		const auto selected = active(item);
		if (selected || over) {
			p.setPen(Qt::NoPen);
			p.setBrush(Over(selected ? 50 : 26));
			p.drawRoundedRect(rect, Px(8), Px(8));
		}
		const auto bright = selected || over || item.bright;
		const auto color = bright ? c.strong : c.muted;
		auto right = rect.x() + rect.width() - Px(8);
		if (item.count) {
			PaintBadge(p, item.count, right, top + height / 2);
			right -= Px(32);
		} else if (!item.right.isEmpty()) {
			p.setPen(c.muted);
			p.setFont(st::normalFont);
			p.drawText(
				rect.adjusted(0, 0, -Px(8), 0),
				int(Qt::AlignRight | Qt::AlignVCenter),
				item.right);
			right -= st::normalFont->width(item.right) + Px(8);
		}
		if (item.bright && !selected && item.kind == Kind::Channel) {
			p.setPen(Qt::NoPen);
			p.setBrush(c.strong);
			p.drawRoundedRect(
				QRectF(-Px(4), top + height / 2. - Px(4), Px(8), Px(8)),
				Px(4),
				Px(4));
		}
		const auto &font = st::semiboldFont;
		if (item.kind == Kind::Chat) {
			const auto peer = item.key.peer();
			const auto size = Px(32);
			const auto userpic = QRect(
				rect.x() + Px(8),
				top + (height - size) / 2,
				size,
				size);
			_userpics.paint(
				p,
				peer,
				userpic,
				(peer->isUser() ? std::optional<int>() : Px(10)));
			if (peer->isUser() && !peer->isSelf()) {
				const auto border = (selected || over)
					? Mix(c.lower, selected ? .2 : .1)
					: c.lower;
				PaintOnline(p, userpic, Online(peer), border);
			}
			const auto left = userpic.x() + size + Px(12);
			const auto available = right - left;
			const auto smaller = style::font(Px(12), 0, 0);
			const auto has = !item.status.isEmpty();
			const auto full = font->height + (has ? smaller->height : 0);
			auto y = top + (height - full) / 2;
			p.setPen(color);
			p.setFont(font);
			p.drawText(
				left,
				y + font->ascent,
				OneLine(item.text, font, available));
			if (has) {
				y += font->height;
				p.setPen(c.muted);
				p.setFont(smaller);
				p.drawText(
					left,
					y + smaller->ascent,
					OneLine(item.status, smaller, available));
			}
			return;
		}
		const auto icon = Px(20);
		PaintIcon(
			p,
			item.icon,
			QRectF(
				rect.x() + Px(item.kind == Kind::Button ? 14 : 8),
				top + (height - icon) / 2.,
				icon,
				icon),
			(item.kind == Kind::Button && bright) ? c.strong : c.muted);
		const auto left = rect.x()
			+ Px(item.kind == Kind::Button ? 14 + 32 - 6 + 12 : 8 + 26);
		p.setPen(color);
		p.setFont(font);
		p.drawText(
			QRect(left, top, right - left, height),
			int(Qt::AlignLeft | Qt::AlignVCenter),
			OneLine(item.text, font, right - left));
	}

	[[nodiscard]] QRect panelButton(Panel button) const {
		const auto size = Px(32);
		const auto top = PanelRect(1, height()).y();
		if (button == Panel::HangUp) {
			return QRect(
				width() - Px(kPanelSkip) - Px(8) - size,
				top - Px(kVoiceHeight) + (Px(kVoiceHeight) - size) / 2,
				size,
				size);
		} else if (button == Panel::Voice) {
			return QRect(
				0,
				top - Px(kVoiceHeight),
				width() - Px(kPanelSkip),
				Px(kVoiceHeight));
		}
		const auto index = (button == Panel::Settings)
			? 0
			: (button == Panel::Sound)
			? 1
			: 2;
		return QRect(
			width() - Px(kPanelSkip) - Px(8) - (index + 1) * size,
			PanelRect(1, height()).y() + (Px(kPanelHeight) - size) / 2,
			size,
			size);
	}
	[[nodiscard]] static bool Muted() {
		const auto voice = CurrentVoice();
		return voice && voice->muted;
	}
	void paintPanel(QPainter &p) {
		Servers::PaintPanelBackground(p, rect(), Px(72) - Px(kPanelSkip));
		auto hq = PainterHighQualityEnabler(p);
		const auto c = CordPalette();
		const auto available = panelButton(Panel::Mic).x() - Px(4);
		p.setClipRect(0, 0, available, height());
		Servers::PaintPanelText(
			p,
			_controller,
			Px(kPanelSkip + 8 + 32 + 10) - Px(72),
			PanelRect(1, height()).y(),
			available);
		p.setClipping(false);
		Servers::PaintVoice(
			p,
			Px(kPanelSkip + 10) - Px(72),
			PanelRect(1, height()).y(),
			Servers::voiceRight(width()) - Px(72));

		const auto sound = Core::App().settings().soundNotify();
		const auto muted = Muted();
		const auto paint = [&](Panel button, Icon icon, bool off) {
			const auto rect = panelButton(button);
			if (_panelOver == button) {
				p.setPen(Qt::NoPen);
				p.setBrush(Over(46));
				p.drawRoundedRect(rect, Px(8), Px(8));
			}
			const auto size = Px(20);
			PaintIcon(
				p,
				icon,
				QRectF(
					rect.x() + (rect.width() - size) / 2.,
					rect.y() + (rect.height() - size) / 2.,
					size,
					size),
				off ? c.danger : c.subtle);
		};
		paint(Panel::Mic, muted ? Icon::MicOff : Icon::Mic, muted);
		paint(
			Panel::Sound,
			sound ? Icon::Headphones : Icon::HeadphonesOff,
			!sound);
		paint(Panel::Settings, Icon::Gear, false);
		if (CurrentVoice()) {
			paint(Panel::HangUp, Icon::CallEnd, false);
		}
	}

	[[nodiscard]] int itemAt(QPoint point) const {
		if (!scrollArea().contains(point)) {
			return -1;
		}
		auto top = scrollArea().y() + Px(8) - _scroll;
		for (auto i = 0; i != int(_items.size()); ++i) {
			const auto height = itemHeight(_items[i]);
			if (point.y() >= top && point.y() < top + height) {
				return (_items[i].kind == Kind::Title) ? -1 : i;
			}
			top += height;
		}
		return -1;
	}
	[[nodiscard]] Panel panelAt(QPoint point) const {
		for (const auto button : {
			Panel::Mic,
			Panel::Sound,
			Panel::Settings,
		}) {
			if (panelButton(button).contains(point)) {
				return button;
			}
		}
		if (CurrentVoice()) {
			for (const auto button : { Panel::HangUp, Panel::Voice }) {
				if (panelButton(button).contains(point)) {
					return button;
				}
			}
		}
		return Panel::None;
	}

	void mouseMoveEvent(QMouseEvent *e) override {
		const auto over = itemAt(e->pos());
		const auto panel = panelAt(e->pos());
		const auto header = this->header().contains(e->pos());
		if (_over != over || _panelOver != panel || _headerOver != header) {
			_over = over;
			_panelOver = panel;
			_headerOver = header;
			setCursor((over >= 0 || panel != Panel::None || header)
				? style::cur_pointer
				: style::cur_default);
			update();
		}
	}
	void leaveEventHook(QEvent *e) override {
		_over = -1;
		_panelOver = Panel::None;
		_headerOver = false;
		update();
		return RpWidget::leaveEventHook(e);
	}
	void mousePressEvent(QMouseEvent *e) override {
		if (e->button() != Qt::LeftButton) {
			return;
		}
		if (header().contains(e->pos())) {
			const auto &place = _state->place.current();
			if (place.type == Place::Type::Home) {
				if (const auto search = _state->actions.search) {
					search();
				}
			} else if (place.peer) {
				showMenu(
					_controller->session().data().history(place.peer),
					mapToGlobal(QPoint(Px(8), header().height())));
			}
			return;
		}
		switch (panelAt(e->pos())) {
		case Panel::HangUp:
			HangUpVoice();
			return;
		case Panel::Voice:
			ShowVoice();
			return;
		case Panel::Settings: _controller->showSettings(); return;
		case Panel::Sound: {
			auto &settings = Core::App().settings();
			settings.setSoundNotify(!settings.soundNotify());
			Core::App().calls().playCordSound(settings.soundNotify()
				? u"undeafen"_q
				: u"deafen"_q);
			Core::App().saveSettingsDelayed();
			update();
		} return;
		case Panel::Mic:
			if (CurrentVoice()) {
				ToggleVoiceMuted();
				update();
			} else {
				_controller->showSettings(::Settings::CallsId());
			}
			return;
		}
		const auto index = itemAt(e->pos());
		if (index >= 0) {
			if (const auto click = _items[index].click) {
				click();
			}
		}
	}
	void contextMenuEvent(QContextMenuEvent *e) override {
		const auto index = itemAt(e->pos());
		if (index >= 0 && _items[index].key) {
			showMenu(_items[index].key, e->globalPos());
		}
	}

	std::vector<Item> _items;
	Data::Forum *_forum = nullptr;
	rpl::lifetime _forumLifetime;
	int _over = -1;
	Panel _panelOver = Panel::None;
	bool _headerOver = false;

};

[[nodiscard]] QColor NameColor(not_null<PeerData*> peer) {
	const auto base = Ui::EmptyUserpic::UserpicColor(
		peer->colorIndex()).color2->c;
	return (CordPalette().chat.lightness() < 128)
		? base.lighter(118)
		: base.darker(118);
}

class InfoColumn final : public Base {
public:
	InfoColumn(
		QWidget *parent,
		not_null<Window::SessionController*> controller,
		Fn<void()> showFull)
	: Base(parent, controller)
	, _showFull(std::move(showFull)) {
		controller->activeChatValue() | rpl::on_next([=](Dialogs::Key key) {
			const auto peer = key.peer();
			if (_peer != peer) {
				_peer = peer;
				_scroll = 0;
				request();
			}
			refresh();
		}, lifetime());
		using Flag = Data::PeerUpdate::Flag;
		controller->session().changes().peerUpdates(
			Flag::Members | Flag::Admins | Flag::About | Flag::FullInfo
		) | rpl::on_next([=](const Data::PeerUpdate &update) {
			if (update.peer != _peer) {
				return;
			}
			// the members can be asked only after the full info is there
			if (const auto channel = _peer->asMegagroup()
				; channel
				&& channel->canViewMembers()
				&& !_membersRequested) {
				_membersRequested = true;
				requestMembers(channel);
			}
			refresh();
		}, lifetime());
	}

private:
	struct Item {
		QString title;
		UserData *user = nullptr;
		QString text;
		QString right;
		Icon icon = Icon::Picture;
		bool online = false;
		bool button = false;
		int height = 0;
		Fn<void()> click;
	};

	[[nodiscard]] QRect scrollArea() const override {
		return rect();
	}
	[[nodiscard]] int contentHeight() const override {
		auto result = top() + Px(16);
		for (const auto &item : _items) {
			result += item.height;
		}
		return result;
	}
	[[nodiscard]] bool card() const {
		return _peer && (_peer->isUser() || _peer->isBroadcast());
	}
	[[nodiscard]] int top() const {
		return card() ? Px(120 + 44 + 60) : Px(8);
	}

	void request() {
		if (!_peer) {
			return;
		}
		_controller->session().api().requestFullPeer(_peer);
		_membersRequested = false;
		if (const auto channel = _peer->asMegagroup()) {
			_membersRequested = channel->canViewMembers();
			requestMembers(channel);
		}
	}
	void requestMembers(not_null<ChannelData*> channel) {
		auto &participants = _controller->session().api().chatParticipants();
		participants.requestLast(channel);
		participants.requestAdmins(channel);
	}

	void addButtons() {
		const auto peer = not_null(_peer);
		const auto add = [&](Icon icon, QString text, Info::Section section) {
			_items.push_back({
				.text = text,
				.icon = icon,
				.button = true,
				.height = Px(44),
				.click = [=] {
					_controller->showSection(
						std::make_shared<Info::Memento>(peer, section));
				},
			});
		};
		using Type = Storage::SharedMediaType;
		add(
			Icon::Picture,
			Text("Фото и видео", "Media"),
			Info::Section(Type::PhotoVideo));
		add(Icon::Archive, Text("Файлы", "Files"), Info::Section(Type::File));
		add(Icon::Hash, Text("Ссылки", "Links"), Info::Section(Type::Link));
		_items.push_back({
			.text = Text("Полный профиль", "View full profile"),
			.icon = Icon::People,
			.button = true,
			.height = Px(44),
			.click = [=] { _showFull(); },
		});
	}

	void refresh() override {
		_items.clear();
		if (!_peer) {
			update();
			return;
		}
		if (card()) {
			if (const auto about = _peer->about(); !about.isEmpty()) {
				_items.push_back({
					.title = _peer->isUser()
						? Text("Обо мне", "About me")
						: Text("Описание", "Description"),
					.text = about,
					.height = aboutHeight(about),
				});
			}
			addButtons();
		} else {
			fillMembers();
		}
		setScroll(_scroll);
		update();
	}

	void fillMembers() {
		auto owner = std::vector<not_null<UserData*>>();
		auto admins = std::vector<not_null<UserData*>>();
		auto online = std::vector<not_null<UserData*>>();
		auto offline = std::vector<not_null<UserData*>>();
		const auto place = [&](
				not_null<UserData*> user,
				bool creator,
				bool admin) {
			(creator
				? owner
				: admin
				? admins
				: Online(user)
				? online
				: offline).push_back(user);
		};
		if (const auto chat = _peer->asChat()) {
			for (const auto &user : chat->participants) {
				place(
					user,
					peerToUser(user->id) == chat->creator,
					chat->admins.contains(user));
			}
		} else if (const auto channel = _peer->asMegagroup()) {
			const auto info = channel->mgInfo.get();
			auto seen = base::flat_set<not_null<UserData*>>();
			const auto add = [&](not_null<UserData*> user) {
				if (seen.emplace(user).second) {
					place(
						user,
						info->creator == user,
						info->lastAdmins.contains(user)
							|| info->admins.contains(peerToUser(user->id)));
				}
			};
			if (info->creator) {
				add(info->creator);
			}
			for (const auto &[user, rights] : info->lastAdmins) {
				add(user);
			}
			for (const auto &user : info->lastParticipants) {
				add(user);
			}
		}
		const auto section = [&](
				QString title,
				std::vector<not_null<UserData*>> &list) {
			if (list.empty()) {
				return;
			}
			ranges::sort(list, [](auto a, auto b) {
				return a->name().compare(b->name(), Qt::CaseInsensitive) < 0;
			});
			_items.push_back({
				.title = title + u" — "_q + QString::number(list.size()),
				.height = Px(40),
			});
			for (const auto &user : list) {
				_items.push_back({
					.user = user,
					.online = Online(user),
					.height = Px(44),
					.click = [=] { _controller->showPeerInfo(user); },
				});
			}
		};
		section(Text("Владелец", "Owner"), owner);
		section(Text("Админы", "Admins"), admins);
		section(Text("В сети", "Online"), online);
		section(Text("Не в сети", "Offline"), offline);
		if (_items.empty()) {
			_items.push_back({
				.title = (_peer->isChannel()
					&& !_peer->asChannel()->canViewMembers())
					? Text("Участники скрыты", "Members are hidden")
					: Text("Загрузка участников...", "Loading members..."),
				.height = Px(40),
			});
		}
		addButtons();
	}

	[[nodiscard]] int aboutHeight(const QString &text) const {
		const auto inner = std::max(width() - 2 * Px(16) - 2 * Px(12), 1);
		return QFontMetrics(st::normalFont->f).boundingRect(
			QRect(0, 0, inner, 10000),
			int(Qt::TextWordWrap),
			text).height() + Px(12 + 20 + 12 + 8);
	}

	void resizeEvent(QResizeEvent *e) override {
		refresh();
	}

	void paintEvent(QPaintEvent *e) override {
		auto p = QPainter(this);
		auto hq = PainterHighQualityEnabler(p);
		const auto c = CordPalette();
		p.fillRect(e->rect(), card() ? c.lower : c.chat);
		if (!_peer) {
			return;
		}
		auto y = -_scroll;
		if (card()) {
			paintCard(p, y);
		}
		y += top();
		for (auto i = 0; i != int(_items.size()); ++i) {
			const auto &item = _items[i];
			if (y + item.height > 0 && y < height()) {
				paintItem(p, item, y, i == _over);
			}
			y += item.height;
		}
		p.fillRect(0, 0, 1, height(), Over(31));
	}

	void paintCard(QPainter &p, int y) {
		const auto c = CordPalette();
		const auto colors = Ui::EmptyUserpic::UserpicColor(
			_peer->colorIndex());
		auto gradient = QLinearGradient(0, y, width(), y + Px(120));
		gradient.setColorAt(0., colors.color1->c);
		gradient.setColorAt(1., colors.color2->c);
		p.fillRect(QRect(0, y, width(), Px(120)), gradient);

		const auto size = Px(80);
		const auto userpic = QRect(Px(16), y + Px(120) - size / 2, size, size);
		const auto border = Px(6);
		p.setPen(Qt::NoPen);
		p.setBrush(c.lower);
		const auto user = _peer->isUser();
		const auto outer = userpic.marginsAdded(
			{ border, border, border, border });
		if (user) {
			p.drawEllipse(outer);
		} else {
			p.drawRoundedRect(outer, Px(26), Px(26));
		}
		_userpics.paint(
			p,
			_peer,
			userpic,
			user ? std::optional<int>() : Px(20));
		if (user && !_peer->isSelf()) {
			PaintOnline(p, userpic, Online(_peer), c.lower);
		}
		const auto font = style::font(Px(19), style::FontFlag::Bold, 0);
		const auto left = Px(16);
		const auto available = width() - 2 * left;
		auto top = userpic.y() + size + Px(12);
		p.setPen(c.strong);
		p.setFont(font);
		p.drawText(
			left,
			top + font->ascent,
			font->elided(_peer->name(), available));
		top += font->height + Px(2);
		auto status = _peer->username().isEmpty()
			? QString()
			: ('@' + _peer->username());
		if (const auto one = _peer->asUser(); one && !one->isBot()) {
			const auto seen = Data::OnlineText(one, base::unixtime::now());
			status += (status.isEmpty() ? QString() : u" · "_q) + seen;
		}
		p.setPen(c.text);
		p.setFont(st::normalFont);
		p.drawText(
			left,
			top + st::normalFont->ascent,
			st::normalFont->elided(status, available));
	}

	void paintItem(QPainter &p, const Item &item, int y, bool over) {
		const auto c = CordPalette();
		const auto &font = st::semiboldFont;
		if (item.user) {
			const auto rect = QRect(
				Px(8),
				y + 1,
				width() - 2 * Px(8),
				item.height - 2);
			if (over) {
				p.setPen(Qt::NoPen);
				p.setBrush(Over(30));
				p.drawRoundedRect(rect, Px(8), Px(8));
			}
			p.setOpacity((item.online || over) ? 1. : .4);
			const auto size = Px(32);
			const auto userpic = QRect(
				rect.x() + Px(8),
				y + (item.height - size) / 2,
				size,
				size);
			_userpics.paint(p, item.user, userpic, std::nullopt);
			if (item.online) {
				PaintOnline(
					p,
					userpic,
					true,
					over ? Mix(c.chat, .12) : c.chat);
			}
			const auto left = userpic.x() + size + Px(12);
			p.setPen(NameColor(item.user));
			p.setFont(font);
			p.drawText(
				QRect(left, y, rect.x() + rect.width() - left, item.height),
				int(Qt::AlignLeft | Qt::AlignVCenter),
				font->elided(
					item.user->name(),
					rect.x() + rect.width() - left - Px(8)));
			p.setOpacity(1.);
			return;
		}
		const auto box = QRect(
			Px(16),
			y + Px(2),
			width() - 2 * Px(16),
			item.height - Px(6));
		if (item.button || !item.text.isEmpty()) {
			p.setPen(Qt::NoPen);
			p.setBrush(over && item.click
				? Mix(card() ? c.chat : c.highest, .14)
				: card() ? c.chat : c.highest);
			p.drawRoundedRect(box, Px(8), Px(8));
		}
		if (item.button) {
			const auto icon = Px(18);
			PaintIcon(
				p,
				item.icon,
				QRectF(
					box.x() + Px(12),
					box.y() + (box.height() - icon) / 2.,
					icon,
					icon),
				c.subtle);
			p.setPen(c.text);
			p.setFont(font);
			p.drawText(
				box.adjusted(Px(12 + 18 + 10), 0, -Px(8), 0),
				int(Qt::AlignLeft | Qt::AlignVCenter),
				item.text);
		} else if (!item.text.isEmpty()) {
			const auto smaller = style::font(
				Px(12),
				style::FontFlag::Bold,
				0);
			p.setPen(c.strong);
			p.setFont(smaller);
			p.drawText(
				box.x() + Px(12),
				box.y() + Px(12) + smaller->ascent,
				item.title);
			p.setPen(c.text);
			p.setFont(st::normalFont);
			p.drawText(
				box.adjusted(Px(12), Px(12 + 20), -Px(12), 0),
				int(Qt::TextWordWrap | Qt::AlignLeft | Qt::AlignTop),
				item.text);
		} else {
			p.setPen(c.muted);
			p.setFont(font);
			p.drawText(
				QRect(Px(16), y + Px(12), width(), item.height - Px(12)),
				int(Qt::AlignLeft | Qt::AlignVCenter),
				item.title);
		}
	}

	[[nodiscard]] int itemAt(QPoint point) const {
		auto y = top() - _scroll;
		for (auto i = 0; i != int(_items.size()); ++i) {
			if (point.y() >= y && point.y() < y + _items[i].height) {
				return _items[i].click ? i : -1;
			}
			y += _items[i].height;
		}
		return -1;
	}
	void mouseMoveEvent(QMouseEvent *e) override {
		const auto over = itemAt(e->pos());
		if (_over != over) {
			_over = over;
			setCursor((over >= 0) ? style::cur_pointer : style::cur_default);
			update();
		}
	}
	void leaveEventHook(QEvent *e) override {
		_over = -1;
		update();
		return RpWidget::leaveEventHook(e);
	}
	void mousePressEvent(QMouseEvent *e) override {
		const auto index = (e->button() == Qt::LeftButton)
			? itemAt(e->pos())
			: -1;
		if (index >= 0) {
			const auto click = _items[index].click;
			click();
		}
	}
	void contextMenuEvent(QContextMenuEvent *e) override {
		const auto index = itemAt(e->pos());
		if (index >= 0 && _items[index].user) {
			showMenu(
				_controller->session().data().history(_items[index].user),
				e->globalPos());
		}
	}

	bool _membersRequested = false;
	const Fn<void()> _showFull;
	PeerData *_peer = nullptr;
	std::vector<Item> _items;
	int _over = -1;

};

} // namespace

void PaintUserpic(QPainter &p, not_null<PeerData*> peer, QRect rect) {
	auto hq = PainterHighQualityEnabler(p);
	auto view = peer->createUserpicView();
	const auto ratio = style::DevicePixelRatio();
	auto image = PeerData::GenerateUserpicImage(
		peer,
		view,
		rect.width() * ratio);
	image.setDevicePixelRatio(ratio);
	p.drawImage(rect.topLeft(), image);
}

not_null<Ui::RpWidget*> CreateInfo(
		not_null<QWidget*> parent,
		not_null<Window::SessionController*> controller,
		Fn<void()> showFull) {
	return Ui::CreateChild<InfoColumn>(
		parent.get(),
		controller,
		std::move(showFull));
}

void PaintIcon(QPainter &p, Icon icon, QRectF rect, QColor color) {
	static auto cache = base::flat_map<
		std::tuple<Icon, int, QRgb>,
		QImage>();
	const auto ratio = style::DevicePixelRatio();
	const auto size = int(std::ceil(rect.width() * ratio));
	auto &image = cache[std::make_tuple(icon, size, color.rgba())];
	if (image.isNull()) {
		image = QImage(
			QSize(size, size),
			QImage::Format_ARGB32_Premultiplied);
		image.fill(Qt::transparent);
		auto svg = QSvgRenderer(QByteArray(
			"<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 24 24'>")
			+ IconBody(icon)
			+ "</svg>");
		auto q = QPainter(&image);
		q.setRenderHint(QPainter::Antialiasing);
		svg.render(&q, QRectF(0, 0, size, size));
		q.setCompositionMode(QPainter::CompositionMode_SourceIn);
		q.fillRect(image.rect(), color);
		q.end();
		image.setDevicePixelRatio(ratio);
	}
	p.drawImage(rect.topLeft(), image);
}

not_null<Ui::RpWidget*> CreateServers(
		not_null<QWidget*> parent,
		not_null<Window::SessionController*> controller) {
	return Ui::CreateChild<Servers>(parent.get(), controller);
}

not_null<Ui::RpWidget*> CreateChannels(
		not_null<QWidget*> parent,
		not_null<Window::SessionController*> controller,
		ChannelsActions actions) {
	return Ui::CreateChild<Channels>(
		parent.get(),
		controller,
		std::move(actions));
}

} // namespace Nano::Cord

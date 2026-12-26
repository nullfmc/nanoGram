/*
This file is part of nanoGram,
an unofficial fork of Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "nano/nano_cord_call.h"

#include "nano/nano_appearance.h"
#include "nano/nano_cord.h"
#include "nano/nano_options.h"

#include "base/timer.h"
#include "base/unique_qptr.h"
#include "calls/calls_call.h"
#include "calls/group/calls_group_call.h"
#include "calls/group/calls_group_common.h"
#include "calls/calls_instance.h"
#include "core/application.h"
#include "data/data_channel.h"
#include "data/data_group_call.h"
#include "data/data_user.h"
#include "main/main_session.h"
#include "mainwindow.h"
#include "settings/sections/settings_calls.h"
#include "ui/effects/animations.h"
#include "ui/empty_userpic.h"
#include "ui/painter.h"
#include "ui/rp_widget.h"
#include "ui/text/format_values.h"
#include "ui/widgets/popup_menu.h"
#include "ui/widgets/rp_window.h"
#include "webrtc/webrtc_video_track.h"
#include "window/window_controller.h"
#include "window/window_session_controller.h"
#include "styles/style_basic.h"
#include "styles/style_menu_icons.h"
#include "styles/style_widgets.h"
#include "styles/style_window.h"

#include <QtGui/QScreen>
#include <QtGui/QWindow>

namespace Nano::Cord {
namespace {

using Calls::Call;
using Calls::GroupCall;
using Calls::MuteState;
using State = Call::State;

constexpr auto kSpeakingLevel = 0.03;
constexpr auto kSpeakingHold = crl::time(350);
constexpr auto kPulse = crl::time(1600);

const auto kGreen = QColor(0x23, 0xa5, 0x5a);
const auto kGreenButton = QColor(0x24, 0x80, 0x46);
const auto kRed = QColor(0xda, 0x37, 0x3c);

[[nodiscard]] int Px(int value) {
	return style::ConvertScale(value);
}

[[nodiscard]] bool Finishing(State state) {
	return (state == State::HangingUp)
		|| (state == State::MigrationHangingUp)
		|| (state == State::Ended)
		|| (state == State::EndedByOtherDevice)
		|| (state == State::FailedHangingUp)
		|| (state == State::Failed);
}

[[nodiscard]] Window::SessionController *ControllerFor(
		not_null<Main::Session*> session) {
	if (Core::App().passcodeLocked()) {
		return nullptr;
	}
	const auto window = Core::App().activePrimaryWindow();
	const auto controller = window ? window->sessionController() : nullptr;
	return (controller && (&controller->session() == session))
		? controller
		: nullptr;
}

void PaintRoundButton(
		QPainter &p,
		QRect rect,
		Icon icon,
		QColor bg,
		QColor fg,
		int radius) {
	auto hq = PainterHighQualityEnabler(p);
	p.setPen(Qt::NoPen);
	p.setBrush(bg);
	p.drawRoundedRect(rect, radius, radius);
	const auto size = Px(24);
	PaintIcon(
		p,
		icon,
		QRectF(
			rect.x() + (rect.width() - size) / 2.,
			rect.y() + (rect.height() - size) / 2.,
			size,
			size),
		fg);
}

void PaintPulse(QPainter &p, QRect userpic, QColor color) {
	auto hq = PainterHighQualityEnabler(p);
	const auto now = crl::now() % kPulse;
	for (const auto shift : { 0, int(kPulse / 2) }) {
		const auto part = ((now + shift) % kPulse) / float64(kPulse);
		const auto add = part * userpic.width() * 0.36;
		color.setAlphaF((1. - part) * 0.5);
		p.setPen(Qt::NoPen);
		p.setBrush(color);
		p.drawEllipse(QRectF(userpic).marginsAdded({ add, add, add, add }));
	}
}

[[nodiscard]] QString CallStatus(not_null<Call*> call);
void ToggleCallMuted(not_null<Call*> call);
void ToggleGroupMuted(not_null<GroupCall*> call);

struct Tile {
	not_null<PeerData*> peer;
	Webrtc::VideoTrack *track = nullptr;
	QColor bg = QColor(0x20, 0x20, 0x24);
	bool muted = false;
	bool mirrored = false;
	bool screen = false;
	float64 speaking = 0.;
};

[[nodiscard]] bool Shown(Webrtc::VideoTrack *track) {
	return track && (track->state() != Webrtc::VideoState::Inactive);
}

void PaintSpeaking(QPainter &p, QRect rect, int radius, float64 speaking) {
	if (speaking <= 0.) {
		return;
	}
	auto color = kGreen;
	color.setAlphaF(speaking);
	p.setPen(QPen(color, Px(3)));
	p.setBrush(Qt::NoBrush);
	p.drawRoundedRect(
		QRectF(rect).adjusted(1.5, 1.5, -1.5, -1.5),
		radius,
		radius);
}

void PaintTile(QPainter &p, QRect rect, const Tile &tile) {
	auto hq = PainterHighQualityEnabler(p);
	const auto radius = Px(8);
	auto path = QPainterPath();
	path.addRoundedRect(rect, radius, radius);
	p.fillPath(path, tile.bg);

	const auto frame = Shown(tile.track)
		? tile.track->frameSize()
		: QSize();
	auto image = QImage();
	if (!frame.isEmpty()) {
		const auto ratio = style::DevicePixelRatio();
		const auto size = frame.scaled(
			rect.size() * ratio,
			Qt::KeepAspectRatio);
		image = tile.track->frame({ .resize = size, .outer = size });
		if (!image.isNull()) {
			if (tile.mirrored) {
				image = std::move(image).mirrored(true, false);
			}
			const auto to = QSizeF(size) / ratio;
			p.save();
			p.setClipPath(path);
			p.fillRect(rect, Qt::black);
			p.drawImage(
				QRectF(
					rect.x() + (rect.width() - to.width()) / 2.,
					rect.y() + (rect.height() - to.height()) / 2.,
					to.width(),
					to.height()),
				image,
				QRectF(image.rect()));
			p.restore();
		}
	}
	if (image.isNull()) {
		const auto size = std::min(Px(80), rect.height() * 42 / 100);
		PaintUserpic(p, tile.peer, QRect(
			rect.x() + (rect.width() - size) / 2,
			rect.y() + (rect.height() - size) / 2,
			size,
			size));
	}
	if (tile.track) {
		tile.track->markFrameShown();
	}

	// the name in the corner
	const auto &font = st::semiboldFont;
	const auto left = tile.muted
		? Icon::MicOff
		: tile.screen
		? Icon::Screen
		: std::optional<Icon>();
	const auto icon = left ? Px(20) : 0;
	const auto text = tile.peer->shortName();
	const auto name = font->elided(
		text,
		std::max(rect.width() - Px(40) - icon, Px(20)));
	const auto label = QRect(
		rect.x() + Px(8),
		rect.y() + rect.height() - Px(8 + 26),
		font->width(name) + Px(16) + icon,
		Px(26));
	p.setPen(Qt::NoPen);
	p.setBrush(QColor(0, 0, 0, 160));
	p.drawRoundedRect(label, Px(6), Px(6));
	if (left) {
		PaintIcon(
			p,
			*left,
			QRectF(label.x() + Px(6), label.y() + Px(5), Px(16), Px(16)),
			Qt::white);
	}
	p.setPen(Qt::white);
	p.setFont(font);
	p.drawText(
		label.adjusted(Px(8) + icon, 0, 0, 0),
		int(Qt::AlignLeft | Qt::AlignVCenter),
		name);
	PaintSpeaking(p, rect, radius, tile.speaking);
}

// Buttons are the same for private and group calls.
enum class Button {
	None,
	Camera,
	Screen,
	Mic,
	More,
	End,
	Answer,
	Redial,
};

struct ButtonPlace {
	Button button = Button::None;
	QRect rect;
};

struct ButtonsState {
	bool muted = false;
	bool forceMuted = false;
	bool raisedHand = false;
	bool camera = false;
	bool screen = false;
	bool incoming = false;
};

[[nodiscard]] std::vector<ButtonPlace> PlaceButtons(
		QSize outer,
		const std::vector<Button> &small,
		const std::vector<Button> &large) {
	auto result = std::vector<ButtonPlace>();
	const auto single = Px(56);
	const auto wide = Px(72);
	const auto tall = Px(48);
	const auto skip = Px(8);
	const auto top = outer.height() - Px(16) - tall;
	const auto total = int(small.size()) * single
		+ int(large.size()) * (wide + skip)
		- (small.empty() ? skip : 0);
	auto left = (outer.width() - total) / 2;
	for (const auto button : small) {
		result.push_back({ button, { left, top, single, tall } });
		left += single;
	}
	if (!small.empty()) {
		left += skip;
	}
	for (const auto button : large) {
		result.push_back({ button, { left, top, wide, tall } });
		left += wide + skip;
	}
	return result;
}

void PaintButtons(
		QPainter &p,
		const std::vector<ButtonPlace> &list,
		const ButtonsState &state,
		Button overButton) {
	auto hq = PainterHighQualityEnabler(p);
	const auto radius = Px(14);
	auto group = QRect();
	for (const auto &[button, rect] : list) {
		if (button == Button::Mic
			|| button == Button::Camera
			|| button == Button::Screen
			|| button == Button::More) {
			group = group.isNull() ? rect : group.united(rect);
		}
	}
	if (!group.isNull()) {
		p.setPen(Qt::NoPen);
		p.setBrush(QColor(0x22, 0x22, 0x27));
		p.drawRoundedRect(group, radius, radius);
	}
	const auto light = QColor(0xe3, 0xe5, 0xe8);
	for (const auto &[button, rect] : list) {
		const auto over = (overButton == button);
		const auto paint = [&](Icon icon, int mode) {
			const auto inner = rect.marginsRemoved(
				{ Px(4), Px(4), Px(4), Px(4) });
			const auto bg = (mode < 0)
				? QColor(0xda, 0x37, 0x3c, over ? 92 : 56)
				: (mode > 0)
				? (over ? kGreen : kGreenButton)
				: QColor(255, 255, 255, over ? 26 : 0);
			PaintRoundButton(
				p,
				inner,
				icon,
				bg,
				(mode < 0) ? QColor(0xf2, 0x3f, 0x43) : light,
				Px(10));
		};
		switch (button) {
		case Button::Mic:
			paint(
				state.muted ? Icon::MicOff : Icon::Mic,
				state.muted ? -1 : 0);
			break;
		case Button::Camera:
			paint(
				state.camera ? Icon::Camera : Icon::CameraOff,
				state.camera ? 1 : 0);
			break;
		case Button::Screen:
			paint(Icon::Screen, state.screen ? 1 : 0);
			break;
		case Button::More: paint(Icon::More, 0); break;
		case Button::End:
			PaintRoundButton(
				p,
				rect,
				Icon::CallEnd,
				over ? kRed.darker(118) : kRed,
				Qt::white,
				radius);
			break;
		case Button::Answer:
		case Button::Redial:
			PaintRoundButton(
				p,
				rect,
				Icon::Call,
				over ? kGreenButton.darker(118) : kGreenButton,
				Qt::white,
				radius);
			break;
		case Button::None: break;
		}
	}
}

[[nodiscard]] Button FindButton(
		const std::vector<ButtonPlace> &list,
		QPoint point) {
	for (const auto &[button, rect] : list) {
		if (rect.contains(point)) {
			return button;
		}
	}
	return Button::None;
}

[[nodiscard]] QString ButtonTooltip(Button button, const ButtonsState &state) {
	switch (button) {
	case Button::Mic: return state.raisedHand
		? Text("Рука поднята, ждём разрешения", "Your hand is raised")
		: state.forceMuted
		? Text("Поднять руку", "Raise hand")
		: state.muted
		? Text("Включить микрофон", "Unmute")
		: Text("Отключить микрофон", "Mute");
	case Button::Camera: return state.camera
		? Text("Выключить камеру", "Turn off camera")
		: Text("Включить камеру", "Turn on camera");
	case Button::Screen: return state.screen
		? Text("Остановить показ экрана", "Stop sharing")
		: Text("Показать экран", "Share your screen");
	case Button::More: return Text("Ещё", "More");
	case Button::End: return state.incoming
		? Text("Отклонить", "Decline")
		: Text("Отключиться", "Disconnect");
	case Button::Answer: return Text("Ответить", "Join call");
	case Button::Redial: return Text("Перезвонить", "Call again");
	case Button::None: break;
	}
	return QString();
}

[[nodiscard]] base::unique_qptr<Ui::PopupMenu> CreateStageMenu(
		not_null<QWidget*> parent,
		not_null<Window::SessionController*> controller,
		Fn<void()> showWindow) {
	auto result = base::make_unique_q<Ui::PopupMenu>(
		parent,
		st::popupMenuWithIcons);
	result->addAction(
		Text("Открыть в отдельном окне", "Open in a separate window"),
		std::move(showWindow),
		&st::menuIconNewWindow);
	result->addAction(
		Text("Настройки звука и видео", "Voice and video settings"),
		crl::guard(controller, [=] {
			controller->showSettings(::Settings::CallsId());
		}),
		&st::menuIconSettings);
	return result;
}

class Stage final : public Ui::RpWidget {
public:
	Stage(
		QWidget *parent,
		not_null<Window::SessionController*> controller,
		not_null<UserData*> user)
	: RpWidget(parent)
	, _controller(controller)
	, _user(user)
	, _second([=] { update(); })
	, _silence([=] { setSpeaking(false); })
	, _pulse([=](crl::time) { update(); return true; }) {
		setMouseTracking(true);
		setAttribute(Qt::WA_OpaquePaintEvent);
		Core::App().calls().currentCallValue(
		) | rpl::on_next([=](Call *call) {
			setCall(call);
		}, lifetime());
		GlassModeChanges() | rpl::on_next([=] {
			setCall(Core::App().calls().currentCall());
		}, lifetime());
		controller->session().downloaderTaskFinished(
		) | rpl::on_next([=] {
			update();
		}, lifetime());
	}

private:
	void setCall(Call *call) {
		_callLifetime.destroy();
		_call = (CordMode() && call && call->user() == _user)
			? call
			: nullptr;
		_over = Button::None;
		_speaking = false;
		_ring.stop();
		_second.cancel();
		_pulse.stop();
		if (_call) {
			_second.callEach(crl::time(500));
			_call->stateValue() | rpl::on_next([=](State state) {
				const auto ringing = _call->isIncomingWaiting()
					|| (state == State::Ringing)
					|| (state == State::Requesting)
					|| (state == State::Waiting);
				if (!ringing) {
					_pulse.stop();
				} else if (!_pulse.animating()) {
					_pulse.start();
				}
				relayout();
			}, _callLifetime);
			rpl::merge(
				_call->mutedValue() | rpl::to_empty,
				_call->remoteAudioStateValue() | rpl::to_empty,
				_call->remoteBatteryStateValue() | rpl::to_empty
			) | rpl::on_next([=] {
				update();
			}, _callLifetime);
			_call->remoteAudioLevels() | rpl::on_next([=](float64 level) {
				if (level > kSpeakingLevel) {
					setSpeaking(true);
					_silence.callOnce(kSpeakingHold);
				}
			}, _callLifetime);
			for (const auto &track : {
				_call->videoIncoming(),
				_call->videoOutgoing(),
			}) {
				track->stateValue() | rpl::on_next([=] {
					relayout();
				}, _callLifetime);
				track->renderNextFrame() | rpl::on_next([=] {
					if (isHidden() || !height()) {
						track->markFrameShown();
					} else {
						update();
					}
				}, _callLifetime);
			}
		}
		relayout();
	}
	void relayout() {
		if (width() > 0) {
			resizeToWidth(width());
		}
		update();
	}
	void setSpeaking(bool speaking) {
		if (_speaking == speaking) {
			return;
		}
		_speaking = speaking;
		_ring.start(
			[=] { update(); },
			speaking ? 0. : 1.,
			speaking ? 1. : 0.,
			crl::time(120));
	}

	[[nodiscard]] bool incomingVideo() const {
		return _call && Shown(_call->videoIncoming());
	}
	[[nodiscard]] bool outgoingVideo() const {
		return _call && Shown(_call->videoOutgoing());
	}

	int resizeGetHeight(int newWidth) override {
		if (!_call) {
			return 0;
		}
		const auto full = parentWidget() ? parentWidget()->height() : 0;
		return (incomingVideo() || outgoingVideo())
			? std::clamp(full * 58 / 100, Px(240), Px(900))
			: std::clamp(full * 38 / 100, Px(216), Px(300));
	}

	[[nodiscard]] std::vector<ButtonPlace> buttons() const {
		if (!_call || Finishing(_call->state())) {
			return {};
		} else if (_call->isIncomingWaiting()) {
			return PlaceButtons(size(), {}, { Button::Answer, Button::End });
		} else if (_call->state() == State::Busy) {
			return PlaceButtons(size(), {}, { Button::Redial, Button::End });
		}
		return PlaceButtons(size(), {
			Button::Mic,
			Button::Camera,
			Button::Screen,
			Button::More,
		}, { Button::End });
	}
	[[nodiscard]] ButtonsState buttonsState() const {
		return {
			.muted = _call->muted(),
			.camera = _call->isSharingCamera(),
			.screen = _call->isSharingScreen(),
			.incoming = _call->isIncomingWaiting(),
		};
	}

	void paintEvent(QPaintEvent *e) override {
		auto p = QPainter(this);
		p.fillRect(e->rect(), QColor(0, 0, 0));
		if (!_call) {
			return;
		}
		const auto area = QRect(
			Px(16),
			Px(16),
			width() - Px(32),
			height() - Px(16 + 48 + 16 + 16));
		if (incomingVideo() || outgoingVideo()) {
			paintTiles(p, area);
		} else {
			paintUserpics(p, area);
		}
		PaintButtons(p, buttons(), buttonsState(), _over);
	}

	void paintTiles(QPainter &p, QRect area) {
		const auto skip = Px(8);
		const auto fit = [](QSize size, QRect rect) {
			const auto scaled = QSize(16, 9).scaled(size, Qt::KeepAspectRatio);
			return QRect(
				rect.x() + (rect.width() - scaled.width()) / 2,
				rect.y() + (rect.height() - scaled.height()) / 2,
				scaled.width(),
				scaled.height());
		};
		// side by side or one over another, what gives bigger pictures
		const auto half = (area.width() - skip) / 2;
		const auto tall = (area.height() - skip) / 2;
		const auto row = QSize(16, 9).scaled(
			half,
			area.height(),
			Qt::KeepAspectRatio);
		const auto column = QSize(16, 9).scaled(
			area.width(),
			tall,
			Qt::KeepAspectRatio);
		auto first = QRect();
		auto second = QRect();
		if (row.width() >= column.width()) {
			const auto left = area.x()
				+ (area.width() - 2 * row.width() - skip) / 2;
			const auto top = area.y() + (area.height() - row.height()) / 2;
			first = QRect(QPoint(left, top), row);
			second = first.translated(row.width() + skip, 0);
		} else {
			const auto left = area.x() + (area.width() - column.width()) / 2;
			const auto top = area.y()
				+ (area.height() - 2 * column.height() - skip) / 2;
			first = QRect(QPoint(left, top), column);
			second = first.translated(0, column.height() + skip);
		}
		if (area.width() < Px(120) || area.height() < Px(60)) {
			first = fit(area.size(), area);
			second = QRect();
		}
		PaintTile(p, first, {
			.peer = _user,
			.track = _call->videoIncoming().get(),
			.muted = (_call->remoteAudioState()
				== Call::RemoteAudioState::Muted),
			.speaking = _ring.value(_speaking ? 1. : 0.),
		});
		if (!second.isEmpty()) {
			PaintTile(p, second, {
				.peer = _controller->session().user(),
				.track = _call->videoOutgoing().get(),
				.muted = _call->muted(),
				.mirrored = !_call->isSharingScreen(),
			});
		}
	}

	void paintUserpics(QPainter &p, QRect area) {
		const auto &font = st::normalFont;
		const auto size = std::min(Px(80), area.height() - Px(40));
		if (size <= 0) {
			return;
		}
		const auto skip = Px(24);
		const auto alone = _call->isIncomingWaiting();
		const auto total = alone ? size : (2 * size + skip);
		const auto top = area.y()
			+ (area.height() - size - Px(16) - font->height) / 2;
		auto left = (width() - total) / 2;

		const auto state = _call->state();
		const auto waiting = _pulse.animating();
		const auto established = (state == State::Established);
		const auto his = QRect(left, top, size, size);
		if (waiting) {
			PaintPulse(p, his, alone ? kGreen : QColor(0x80, 0x84, 0x8e));
		}
		if (!waiting && !established) {
			p.setOpacity(0.5);
		}
		PaintUserpic(p, _user, his);
		p.setOpacity(1.);
		paintRing(p, his, _ring.value(_speaking ? 1. : 0.));
		if (established
			&& _call->remoteAudioState() == Call::RemoteAudioState::Muted) {
			paintMuted(p, his);
		}
		if (!alone) {
			left += size + skip;
			const auto mine = QRect(left, top, size, size);
			PaintUserpic(p, _controller->session().user(), mine);
			if (_call->muted()) {
				paintMuted(p, mine);
			}
		}
		p.setPen(QColor(0xb5, 0xba, 0xc1));
		p.setFont(font);
		p.drawText(
			QRect(area.x(), top + size + Px(16), area.width(), font->height),
			int(Qt::AlignCenter),
			font->elided(CallStatus(_call), area.width()));
	}
	void paintRing(QPainter &p, QRect userpic, float64 speaking) {
		if (speaking <= 0.) {
			return;
		}
		auto hq = PainterHighQualityEnabler(p);
		auto color = kGreen;
		color.setAlphaF(speaking);
		const auto line = Px(3) * 1.;
		const auto gap = Px(3) + line / 2.;
		p.setPen(QPen(color, line));
		p.setBrush(Qt::NoBrush);
		p.drawEllipse(QRectF(userpic).marginsAdded({ gap, gap, gap, gap }));
	}
	void paintMuted(QPainter &p, QRect userpic) {
		auto hq = PainterHighQualityEnabler(p);
		const auto size = Px(26);
		const auto rect = QRect(
			userpic.x() + userpic.width() - size + Px(3),
			userpic.y() + userpic.height() - size + Px(3),
			size,
			size);
		p.setPen(QPen(Qt::black, Px(3)));
		p.setBrush(kRed);
		p.drawEllipse(rect);
		const auto icon = Px(14);
		PaintIcon(
			p,
			Icon::MicOff,
			QRectF(
				rect.x() + (size - icon) / 2.,
				rect.y() + (size - icon) / 2.,
				icon,
				icon),
			Qt::white);
	}

	void mouseMoveEvent(QMouseEvent *e) override {
		const auto over = FindButton(buttons(), e->pos());
		if (_over != over) {
			_over = over;
			setCursor((over != Button::None)
				? style::cur_pointer
				: style::cur_default);
			setToolTip(_call
				? ButtonTooltip(over, buttonsState())
				: QString());
			update();
		}
	}
	void leaveEventHook(QEvent *e) override {
		_over = Button::None;
		update();
		return RpWidget::leaveEventHook(e);
	}
	void mousePressEvent(QMouseEvent *e) override {
		if (e->button() != Qt::LeftButton || !_call) {
			return;
		}
		const auto call = not_null(_call);
		switch (FindButton(buttons(), e->pos())) {
		case Button::Mic: ToggleCallMuted(call); break;
		case Button::Camera:
			call->toggleCameraSharing(!call->isSharingCamera());
			break;
		case Button::Screen:
			Core::App().calls().toggleCallScreencast(
				call,
				_controller->uiShow(),
				window());
			break;
		case Button::More: showMenu(e->globalPos()); break;
		case Button::End: call->hangup(); return;
		case Button::Answer: call->answer(); return;
		case Button::Redial: call->redial(); return;
		case Button::None: break;
		}
		update();
	}
	void showMenu(QPoint global) {
		_menu = CreateStageMenu(this, _controller, crl::guard(this, [=] {
			if (_call) {
				Core::App().calls().showInfoPanel(not_null(_call));
			}
		}));
		_menu->popup(global);
	}

	const not_null<Window::SessionController*> _controller;
	const not_null<UserData*> _user;
	Call *_call = nullptr;
	rpl::lifetime _callLifetime;
	base::Timer _second;
	base::Timer _silence;
	Ui::Animations::Basic _pulse;
	Ui::Animations::Simple _ring;
	bool _speaking = false;
	Button _over = Button::None;
	base::unique_qptr<Ui::PopupMenu> _menu;

};

// A group call: a tile for everyone, videos are first.
class GroupStage final : public Ui::RpWidget {
public:
	GroupStage(
		QWidget *parent,
		not_null<Window::SessionController*> controller,
		not_null<PeerData*> peer)
	: RpWidget(parent)
	, _controller(controller)
	, _peer(peer)
	, _second([=] { update(); }) {
		setMouseTracking(true);
		setAttribute(Qt::WA_OpaquePaintEvent);
		Core::App().calls().currentGroupCallValue(
		) | rpl::on_next([=](GroupCall *call) {
			setCall(call);
		}, lifetime());
		GlassModeChanges() | rpl::on_next([=] {
			setCall(Core::App().calls().currentGroupCall());
		}, lifetime());
		controller->session().downloaderTaskFinished(
		) | rpl::on_next([=] {
			update();
		}, lifetime());
	}

private:
	void setCall(GroupCall *call) {
		_callLifetime.destroy();
		_tracks.clear();
		_real = nullptr;
		_over = Button::None;
		_second.cancel();
		_call = (CordMode()
			&& call
			&& call->peer() == _peer
			&& !call->conference()
			&& !call->rtmp()
			&& !call->scheduleDate()) ? call : nullptr;
		if (_call) {
			_second.callEach(crl::time(1000));
			_call->real(
			) | rpl::on_next([=](not_null<Data::GroupCall*> real) {
				_real = real;
				_realLifetime.destroy();
				real->participantUpdated() | rpl::on_next([=] {
					refresh();
				}, _realLifetime);
				real->participantsReloaded() | rpl::on_next([=] {
					refresh();
				}, _realLifetime);
				real->participantSpeaking() | rpl::on_next([=] {
					update();
				}, _realLifetime);
				if (real->participants().empty()) {
					real->requestParticipants();
				}
				refresh();
			}, _callLifetime);
			_callLifetime.add([=] {
				_realLifetime.destroy();
				_real = nullptr;
			});
			rpl::merge(
				_call->stateValue() | rpl::to_empty,
				_call->mutedValue() | rpl::to_empty,
				_call->isSharingCameraValue() | rpl::to_empty,
				_call->isSharingScreenValue() | rpl::to_empty
			) | rpl::on_next([=] {
				update();
			}, _callLifetime);
			_call->videoStreamActiveUpdates() | rpl::on_next([=] {
				_tracks.clear();
				crl::on_main(this, [=] { refresh(); });
			}, _callLifetime);
		}
		refresh();
	}
	void refresh() {
		_tracks.clear();
		if (_call) {
			for (const auto &[endpoint, track] : _call->activeVideoTracks()) {
				const auto raw = GroupCall::TrackPointer(track);
				raw->renderNextFrame() | rpl::on_next([=] {
					if (isHidden() || !height()) {
						raw->markFrameShown();
					} else {
						update();
					}
				}, _tracks[endpoint]);
				raw->stateValue() | rpl::skip(1) | rpl::on_next([=] {
					update();
				}, _tracks[endpoint]);
				_call->requestVideoQuality(
					endpoint,
					(endpoint.type == Calls::VideoEndpointType::Screen
						|| _call->activeVideoTracks().size() < 3)
						? Calls::Group::VideoQuality::Full
						: Calls::Group::VideoQuality::Medium);
			}
		}
		if (width() > 0) {
			resizeToWidth(width());
		}
		update();
	}

	int resizeGetHeight(int newWidth) override {
		if (!_call) {
			return 0;
		}
		const auto full = parentWidget() ? parentWidget()->height() : 0;
		return _call->activeVideoTracks().empty()
			? std::clamp(full * 42 / 100, Px(216), Px(420))
			: std::clamp(full * 60 / 100, Px(240), Px(900));
	}

	[[nodiscard]] static QColor TileColor(not_null<PeerData*> peer) {
		const auto base = Ui::EmptyUserpic::UserpicColor(
			peer->colorIndex()).color2->c;
		return QColor::fromHsvF(
			std::max(base.hsvHueF(), 0.f),
			base.hsvSaturationF() * 0.55f,
			0.36f);
	}
	[[nodiscard]] std::vector<Tile> tiles() const {
		auto result = std::vector<Tile>();
		const auto self = _call->joinAs();
		const auto selfMuted = (_call->muted() != MuteState::Active)
			&& (_call->muted() != MuteState::PushToTalk);
		auto videos = base::flat_set<not_null<PeerData*>>();
		const auto muted = [&](not_null<PeerData*> peer) {
			if (peer == self) {
				return selfMuted;
			} else if (_real) {
				if (const auto entry = _real->participantByPeer(peer)) {
					return entry->muted;
				}
			}
			return false;
		};
		const auto speaking = [&](not_null<PeerData*> peer) {
			const auto entry = _real
				? _real->participantByPeer(peer)
				: nullptr;
			return (entry && entry->speaking && !muted(peer)) ? 1. : 0.;
		};
		for (const auto &[endpoint, track] : _call->activeVideoTracks()) {
			const auto peer = GroupCall::TrackPeer(track);
			const auto screen = (endpoint.type
				== Calls::VideoEndpointType::Screen);
			result.push_back({
				.peer = peer,
				.track = GroupCall::TrackPointer(track).get(),
				.bg = TileColor(peer),
				.muted = !screen && muted(peer),
				.mirrored = !screen && (peer == self),
				.screen = screen,
				.speaking = screen ? 0. : speaking(peer),
			});
			if (!screen) {
				videos.emplace(peer);
			}
		}
		const auto add = [&](not_null<PeerData*> peer) {
			if (!videos.contains(peer)) {
				result.push_back({
					.peer = peer,
					.bg = TileColor(peer),
					.muted = muted(peer),
					.speaking = speaking(peer),
				});
			}
		};
		add(self);
		if (_real) {
			for (const auto &participant : _real->participants()) {
				if (participant.peer != self) {
					add(participant.peer);
				}
			}
		}
		return result;
	}

	void paintEvent(QPaintEvent *e) override {
		auto p = QPainter(this);
		p.fillRect(e->rect(), QColor(0, 0, 0));
		if (!_call) {
			return;
		}
		const auto area = QRect(
			Px(16),
			Px(16),
			width() - Px(32),
			height() - Px(16 + 48 + 16 + 16));
		if (area.width() > Px(80) && area.height() > Px(40)) {
			paintGrid(p, area);
		}
		PaintButtons(p, buttons(), buttonsState(), _over);
	}
	void paintGrid(QPainter &p, QRect area) {
		constexpr auto kMaxTiles = 16;
		const auto list = tiles();
		const auto total = std::max(
			int(list.size()),
			_real ? _real->fullCount() : 0);
		const auto skip = Px(8);

		// the count of columns that gives the biggest tiles
		const auto count = std::min(int(list.size()), kMaxTiles);
		auto columns = 1;
		auto best = QSize();
		for (auto i = 1; i <= count; ++i) {
			const auto rows = (count + i - 1) / i;
			const auto cell = QSize(
				(area.width() - (i - 1) * skip) / i,
				(area.height() - (rows - 1) * skip) / rows);
			if (cell.width() <= 0 || cell.height() <= 0) {
				continue;
			}
			const auto size = QSize(16, 9).scaled(cell, Qt::KeepAspectRatio);
			if (size.width() > best.width()) {
				best = size;
				columns = i;
			}
		}
		if (best.isEmpty()) {
			return;
		}
		const auto rows = (count + columns - 1) / columns;
		auto top = area.y()
			+ (area.height() - rows * best.height() - (rows - 1) * skip) / 2;
		for (auto row = 0; row != rows; ++row) {
			const auto from = row * columns;
			const auto now = std::min(columns, count - from);
			auto left = area.x()
				+ (area.width() - now * best.width() - (now - 1) * skip) / 2;
			for (auto i = from; i != from + now; ++i) {
				const auto rect = QRect(QPoint(left, top), best);
				const auto rest = total - i;
				if (i + 1 == kMaxTiles && rest > 1) {
					paintRest(p, rect, rest);
				} else {
					PaintTile(p, rect, list[i]);
				}
				left += best.width() + skip;
			}
			top += best.height() + skip;
		}
		for (auto i = count; i < int(list.size()); ++i) {
			if (list[i].track) {
				list[i].track->markFrameShown();
			}
		}
	}
	void paintRest(QPainter &p, QRect rect, int count) {
		auto hq = PainterHighQualityEnabler(p);
		p.setPen(Qt::NoPen);
		p.setBrush(QColor(0x2b, 0x2b, 0x31));
		p.drawRoundedRect(rect, Px(8), Px(8));
		p.setPen(Qt::white);
		p.setFont(st::semiboldFont);
		p.drawText(rect, int(Qt::AlignCenter), '+' + QString::number(count));
	}

	[[nodiscard]] std::vector<ButtonPlace> buttons() const {
		return PlaceButtons(size(), {
			Button::Mic,
			Button::Camera,
			Button::Screen,
			Button::More,
		}, { Button::End });
	}
	[[nodiscard]] ButtonsState buttonsState() const {
		const auto muted = _call->muted();
		return {
			.muted = (muted != MuteState::Active)
				&& (muted != MuteState::PushToTalk),
			.forceMuted = (muted == MuteState::ForceMuted),
			.raisedHand = (muted == MuteState::RaisedHand),
			.camera = _call->isSharingCamera(),
			.screen = _call->isSharingScreen(),
		};
	}

	void mouseMoveEvent(QMouseEvent *e) override {
		if (!_call) {
			return;
		}
		const auto over = FindButton(buttons(), e->pos());
		if (_over != over) {
			_over = over;
			setCursor((over != Button::None)
				? style::cur_pointer
				: style::cur_default);
			setToolTip(ButtonTooltip(over, buttonsState()));
			update();
		}
	}
	void leaveEventHook(QEvent *e) override {
		_over = Button::None;
		update();
		return RpWidget::leaveEventHook(e);
	}
	void mousePressEvent(QMouseEvent *e) override {
		if (e->button() != Qt::LeftButton || !_call) {
			return;
		}
		const auto call = not_null(_call);
		switch (FindButton(buttons(), e->pos())) {
		case Button::Mic: ToggleGroupMuted(call); break;
		case Button::Camera:
			call->toggleVideo(!call->isSharingCamera());
			break;
		case Button::Screen:
			Core::App().calls().toggleCallScreencast(
				call,
				_controller->uiShow(),
				window());
			break;
		case Button::More:
			_menu = CreateStageMenu(this, _controller, crl::guard(this, [=] {
				if (_call) {
					Core::App().calls().showInfoPanel(not_null(_call));
				}
			}));
			_menu->popup(e->globalPos());
			break;
		case Button::End: call->hangup(); return;
		default: break;
		}
		update();
	}

	const not_null<Window::SessionController*> _controller;
	const not_null<PeerData*> _peer;
	GroupCall *_call = nullptr;
	Data::GroupCall *_real = nullptr;
	base::flat_map<Calls::VideoEndpoint, rpl::lifetime> _tracks;
	rpl::lifetime _realLifetime;
	rpl::lifetime _callLifetime;
	base::Timer _second;
	Button _over = Button::None;
	base::unique_qptr<Ui::PopupMenu> _menu;

};

// Inside of the window when it is active, otherwise a window of its own.
class IncomingCard final : public Ui::RpWidget {
public:
	IncomingCard(
		QWidget *parent,
		not_null<Window::SessionController*> controller,
		not_null<Call*> call)
	: RpWidget(parent)
	, _controller(controller)
	, _call(call)
	, _user(call->user())
	, _pulse([=](crl::time) { update(); return true; }) {
		setMouseTracking(true);
		resize(Px(kWidth) + 2 * shadow(), Px(kHeight) + 2 * shadow());
		if (!parent) {
			setWindowFlags(Qt::Window
				| Qt::FramelessWindowHint
				| Qt::WindowStaysOnTopHint);
			setAttribute(Qt::WA_TranslucentBackground);
			setAttribute(Qt::WA_ShowWithoutActivating);
			setWindowTitle(Text("Входящий звонок", "Incoming call"));
			setFixedSize(size());
			if (const auto screen = controller->widget()->screen()) {
				const auto area = screen->availableGeometry();
				move(area.center() - rect().center());
			}
		} else {
			parent->installEventFilter(this);
			center();
		}
		_pulse.start();
	}

private:
	static constexpr auto kWidth = 256;
	static constexpr auto kHeight = 312;

	// the desktop draws frames around the whole window, with the shadow
	[[nodiscard]] int shadow() const {
		return parentWidget() ? Px(24) : 0;
	}
	[[nodiscard]] QRect card() const {
		return rect().marginsRemoved(
			{ shadow(), shadow(), shadow(), shadow() });
	}
	[[nodiscard]] QRect decline() const {
		const auto size = Px(56);
		const auto inner = card();
		return QRect(
			inner.x() + inner.width() / 2 - size - Px(16),
			inner.y() + inner.height() - size - Px(28),
			size,
			size);
	}
	[[nodiscard]] QRect answer() const {
		return decline().translated(decline().width() + Px(32), 0);
	}
	void center() {
		if (const auto parent = parentWidget()) {
			move(
				(parent->width() - width()) / 2,
				(parent->height() - height()) / 2);
		}
	}
	bool eventFilter(QObject *object, QEvent *e) override {
		if (object == parentWidget() && e->type() == QEvent::Resize) {
			center();
		}
		return RpWidget::eventFilter(object, e);
	}

	void paintEvent(QPaintEvent *e) override {
		auto p = QPainter(this);
		auto hq = PainterHighQualityEnabler(p);
		const auto c = CordPalette();
		const auto inner = card();
		const auto radius = Px(12);
		p.setPen(Qt::NoPen);
		for (auto i = shadow(); i > 0; i -= 2) {
			p.setBrush(QColor(0, 0, 0, 7));
			p.drawRoundedRect(
				inner.marginsAdded({ i, i - Px(4), i, i }),
				radius + i,
				radius + i);
		}
		p.setPen(QPen(QColor(0x97, 0x97, 0x9f, 46), 1.));
		p.setBrush(c.highest);
		p.drawRoundedRect(
			QRectF(inner).adjusted(.5, .5, -.5, -.5),
			radius,
			radius);

		const auto size = Px(80);
		const auto userpic = QRect(
			inner.x() + (inner.width() - size) / 2,
			inner.y() + Px(36),
			size,
			size);
		PaintPulse(p, userpic, kGreen);
		PaintUserpic(p, _user, userpic);

		const auto name = style::font(Px(20), style::FontFlag::Bold, 0);
		auto top = userpic.y() + userpic.height() + Px(22);
		const auto available = inner.width() - Px(32);
		p.setPen(c.strong);
		p.setFont(name);
		p.drawText(
			QRect(inner.x() + Px(16), top, available, name->height),
			int(Qt::AlignCenter),
			name->elided(_user->name(), available));
		top += name->height + Px(4);
		p.setPen(c.subtle);
		p.setFont(st::normalFont);
		p.drawText(
			QRect(
				inner.x() + Px(16),
				top,
				available,
				st::normalFont->height),
			int(Qt::AlignCenter),
			Text("Входящий звонок...", "Incoming call..."));

		PaintRoundButton(
			p,
			decline(),
			Icon::CallEnd,
			(_over < 0) ? kRed.darker(118) : kRed,
			Qt::white,
			decline().width() / 2);
		PaintRoundButton(
			p,
			answer(),
			Icon::Call,
			(_over > 0) ? kGreenButton.darker(118) : kGreenButton,
			Qt::white,
			answer().width() / 2);
	}

	[[nodiscard]] int buttonAt(QPoint point) const {
		return decline().contains(point)
			? -1
			: answer().contains(point)
			? 1
			: 0;
	}
	void mouseMoveEvent(QMouseEvent *e) override {
		const auto over = buttonAt(e->pos());
		if (_over != over) {
			_over = over;
			setCursor(over ? style::cur_pointer : style::cur_default);
			update();
		}
	}
	void mousePressEvent(QMouseEvent *e) override {
		if (e->button() != Qt::LeftButton) {
			return;
		}
		const auto button = buttonAt(e->pos());
		if (button < 0) {
			_call->hangup();
		} else if (button > 0) {
			const auto call = _call;
			ShowCall(call);
			call->answer();
		} else if (!parentWidget()) {
			if (const auto handle = windowHandle()) {
				handle->startSystemMove();
			}
		}
	}

	const not_null<Window::SessionController*> _controller;
	const not_null<Call*> _call;
	const not_null<UserData*> _user;
	Ui::Animations::Basic _pulse;
	int _over = 0;

};

void ShowIncoming(
		not_null<Window::SessionController*> controller,
		not_null<Call*> call) {
	const auto window = controller->widget();
	const auto inside = window->isActive() && !window->isMinimized();
	const auto card = QPointer<Ui::RpWidget>(new IncomingCard(
		inside ? window.get() : nullptr,
		controller,
		call));
	// the card can be asked to close from its own click handler
	const auto close = [=] {
		if (card) {
			card->hide();
			card->deleteLater();
		}
	};
	call->lifetime().add(close);
	controller->lifetime().add(close);
	call->stateValue() | rpl::on_next([=] {
		if (!call->isIncomingWaiting()) {
			close();
		}
	}, card->lifetime());
	card->show();
	card->raise();
}

// Both sides are heard, like when someone starts a stream in a channel.
void SubscribeToSounds(not_null<Call*> call) {
	const auto play = [=](bool shown, bool screen) {
		if (CordMode() && call->state() == State::Established) {
			Core::App().calls().playCordSound(screen
				? (shown ? u"stream_on"_q : u"stream_off"_q)
				: (shown ? u"camera_on"_q : u"camera_off"_q));
		}
	};
	const auto subscribe = [&](
			not_null<Webrtc::VideoTrack*> track,
			Fn<bool()> screen) {
		struct Was {
			bool shown = false;
			bool screen = false;
		};
		const auto was = call->lifetime().make_state<Was>();
		track->stateValue() | rpl::on_next([=](Webrtc::VideoState state) {
			const auto shown = (state != Webrtc::VideoState::Inactive);
			if (was->shown == shown) {
				return;
			}
			was->shown = shown;
			if (shown) {
				// the kind of the source is set after the state
				crl::on_main(call, [=] {
					if (was->shown) {
						was->screen = screen();
						play(true, was->screen);
					}
				});
			} else {
				play(false, was->screen);
			}
		}, call->lifetime());
	};
	subscribe(call->videoOutgoing(), [=] { return call->isSharingScreen(); });
	// what the other side shows is not said by the protocol
	subscribe(call->videoIncoming(), [] { return false; });
}

void SubscribeToSounds(not_null<GroupCall*> call) {
	const auto play = [=](const QString &name) {
		if (CordMode()) {
			Core::App().calls().playCordSound(name);
		}
	};
	call->videoStreamActiveUpdates(
	) | rpl::on_next([=](const Calls::VideoStateToggle &update) {
		const auto screen = (update.endpoint.type
			== Calls::VideoEndpointType::Screen);
		play(screen
			? (update.value ? u"stream_on"_q : u"stream_off"_q)
			: (update.value ? u"camera_on"_q : u"camera_off"_q));
	}, call->lifetime());
}

QString CallStatus(not_null<Call*> call) {
	if (call->isIncomingWaiting()) {
		return Text("Входящий звонок...", "Incoming call...");
	}
	switch (call->state()) {
	case State::Established:
		return Ui::FormatDurationText(call->getDurationMs() / 1000);
	case State::Ringing: return Text("Звоним...", "Ringing...");
	case State::Busy: return Text("Не отвечает", "No answer");
	case State::Failed:
	case State::FailedHangingUp:
		return Text("Не получилось соединиться", "Could not connect");
	case State::HangingUp:
	case State::MigrationHangingUp:
	case State::Ended:
	case State::EndedByOtherDevice:
		return Text("Звонок завершён", "Call ended");
	default: break;
	}
	return Text("Соединение...", "Connecting...");
}

void ToggleCallMuted(not_null<Call*> call) {
	call->setMuted(!call->muted());
	Core::App().calls().playCordSound(call->muted()
		? u"mute"_q
		: u"unmute"_q);
}

void ToggleGroupMuted(not_null<GroupCall*> call) {
	const auto was = call->muted();
	if (was == MuteState::RaisedHand) {
		return;
	}
	call->setMutedAndUpdate((was == MuteState::ForceMuted)
		? MuteState::RaisedHand
		: (was == MuteState::Muted)
		? MuteState::Active
		: MuteState::Muted);
	if (was != MuteState::ForceMuted) {
		Core::App().calls().playCordSound((was == MuteState::Muted)
			? u"unmute"_q
			: u"mute"_q);
	}
}

[[nodiscard]] bool Suits(not_null<GroupCall*> call) {
	return CordMode()
		&& !call->conference()
		&& !call->rtmp()
		&& !call->scheduleDate();
}

template <typename CallType>
void KeepReachable(not_null<CallType*> call) {
	// the call must stay reachable without the stage
	rpl::merge(
		GlassModeChanges() | rpl::filter([] {
			return !CordMode();
		}) | rpl::to_empty,
		Core::App().passcodeLockChanges() | rpl::filter([](bool locked) {
			return locked;
		}) | rpl::to_empty
	) | rpl::on_next([=] {
		Core::App().calls().showInfoPanel(call);
	}, call->lifetime());
}

} // namespace

bool TakeCall(not_null<Call*> call) {
	if (!CordMode() || call->conferenceInvite()) {
		return false;
	}
	const auto controller = ControllerFor(&call->user()->session());
	if (!controller) {
		return false;
	}
	if (call->type() == Call::Type::Incoming) {
		ShowIncoming(controller, call);
	} else {
		const auto user = call->user();
		crl::on_main(controller, [=] {
			if (controller->activeChatCurrent().peer() != user) {
				controller->showPeerHistory(user);
			}
		});
	}
	SubscribeToSounds(call);

	KeepReachable(call);
	return true;
}

bool ShowCall(not_null<Call*> call) {
	if (!CordMode() || call->conferenceInvite()) {
		return false;
	}
	const auto controller = ControllerFor(&call->user()->session());
	if (!controller) {
		return false;
	}
	controller->window().activate();
	if (controller->activeChatCurrent().peer() != call->user()) {
		controller->showPeerHistory(call->user());
	}
	return true;
}

bool TakeCall(not_null<GroupCall*> call) {
	const auto controller = Suits(call)
		? ControllerFor(&call->peer()->session())
		: nullptr;
	if (!controller) {
		return false;
	}
	const auto peer = call->peer();
	crl::on_main(controller, [=] {
		if (controller->activeChatCurrent().peer() != peer) {
			controller->showPeerHistory(peer);
		}
	});
	SubscribeToSounds(call);
	KeepReachable(call);
	return true;
}

bool ShowCall(not_null<GroupCall*> call) {
	const auto controller = Suits(call)
		? ControllerFor(&call->peer()->session())
		: nullptr;
	if (!controller) {
		return false;
	}
	controller->window().activate();
	if (controller->activeChatCurrent().peer() != call->peer()) {
		controller->showPeerHistory(call->peer());
	}
	return true;
}

std::optional<Voice> CurrentVoice() {
	auto &calls = Core::App().calls();
	const auto connected = Text(
		"Голосовая связь подключена",
		"Voice Connected");
	if (const auto call = calls.currentCall()) {
		if (call->isIncomingWaiting()) {
			return {};
		}
		const auto established = (call->state() == State::Established);
		return Voice{
			.title = established ? connected : CallStatus(call),
			.details = established
				? (call->user()->name() + u" · "_q + CallStatus(call))
				: call->user()->name(),
			.connected = established,
			.muted = call->muted(),
		};
	} else if (const auto call = calls.currentGroupCall()) {
		const auto joined = (call->state() == GroupCall::State::Joined);
		return Voice{
			.title = joined
				? connected
				: Text("Соединение...", "Connecting..."),
			.details = call->peer()->name(),
			.connected = joined,
			.muted = (call->muted() != MuteState::Active)
				&& (call->muted() != MuteState::PushToTalk),
		};
	}
	return {};
}

void ToggleVoiceMuted() {
	auto &calls = Core::App().calls();
	if (const auto call = calls.currentCall()) {
		ToggleCallMuted(call);
	} else if (const auto call = calls.currentGroupCall()) {
		ToggleGroupMuted(call);
	}
}

void HangUpVoice() {
	auto &calls = Core::App().calls();
	if (const auto call = calls.currentCall()) {
		call->hangup();
	} else if (const auto call = calls.currentGroupCall()) {
		call->hangup();
	}
}

void ShowVoice() {
	auto &calls = Core::App().calls();
	if (const auto call = calls.currentCall()) {
		if (!ShowCall(call)) {
			calls.showInfoPanel(call);
		}
	} else if (const auto call = calls.currentGroupCall()) {
		if (!ShowCall(call)) {
			calls.showInfoPanel(call);
		}
	}
}

not_null<Ui::RpWidget*> CreateCallStage(
		not_null<QWidget*> parent,
		not_null<Window::SessionController*> controller,
		not_null<PeerData*> peer) {
	if (const auto user = peer->asUser()) {
		return Ui::CreateChild<Stage>(parent.get(), controller, user);
	}
	return Ui::CreateChild<GroupStage>(parent.get(), controller, peer);
}

} // namespace Nano::Cord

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
#include "calls/calls_instance.h"
#include "core/application.h"
#include "data/data_user.h"
#include "main/main_session.h"
#include "mainwindow.h"
#include "settings/sections/settings_calls.h"
#include "ui/effects/animations.h"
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

#include <QtGui/QWindow>

namespace Nano::Cord {
namespace {

using Calls::Call;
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
		not_null<Call*> call) {
	if (Core::App().passcodeLocked()) {
		return nullptr;
	}
	const auto window = Core::App().activePrimaryWindow();
	const auto controller = window ? window->sessionController() : nullptr;
	return (controller && (&controller->session() == &call->user()->session()))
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
	struct Place {
		Button button = Button::None;
		QRect rect;
	};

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

	[[nodiscard]] static bool Shown(not_null<Webrtc::VideoTrack*> track) {
		return (track->state() != Webrtc::VideoState::Inactive);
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

	[[nodiscard]] std::vector<Place> buttons() const {
		auto result = std::vector<Place>();
		if (!_call || Finishing(_call->state())) {
			return result;
		}
		const auto single = Px(56);
		const auto wide = Px(72);
		const auto tall = Px(48);
		const auto skip = Px(8);
		const auto top = height() - Px(16) - tall;
		if (_call->isIncomingWaiting()) {
			auto left = (width() - 2 * wide - skip) / 2;
			result.push_back({ Button::Answer, { left, top, wide, tall } });
			left += wide + skip;
			result.push_back({ Button::End, { left, top, wide, tall } });
			return result;
		} else if (_call->state() == State::Busy) {
			auto left = (width() - 2 * wide - skip) / 2;
			result.push_back({ Button::Redial, { left, top, wide, tall } });
			left += wide + skip;
			result.push_back({ Button::End, { left, top, wide, tall } });
			return result;
		}
		auto left = (width() - 4 * single - skip - wide) / 2;
		for (const auto button : {
			Button::Mic,
			Button::Camera,
			Button::Screen,
			Button::More,
		}) {
			result.push_back({ button, { left, top, single, tall } });
			left += single;
		}
		left += skip;
		result.push_back({ Button::End, { left, top, wide, tall } });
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
		if (incomingVideo() || outgoingVideo()) {
			paintTiles(p, area);
		} else {
			paintUserpics(p, area);
		}
		paintButtons(p);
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
		paintTile(
			p,
			first,
			_user,
			_call->videoIncoming(),
			_call->remoteAudioState() == Call::RemoteAudioState::Muted,
			false,
			_ring.value(_speaking ? 1. : 0.));
		if (!second.isEmpty()) {
			paintTile(
				p,
				second,
				_controller->session().user(),
				_call->videoOutgoing(),
				_call->muted(),
				!_call->isSharingScreen(),
				0.);
		}
	}

	void paintTile(
			QPainter &p,
			QRect rect,
			not_null<UserData*> user,
			not_null<Webrtc::VideoTrack*> track,
			bool muted,
			bool mirrored,
			float64 speaking) {
		auto hq = PainterHighQualityEnabler(p);
		const auto radius = Px(8);
		auto path = QPainterPath();
		path.addRoundedRect(rect, radius, radius);
		p.fillPath(path, QColor(0x20, 0x20, 0x24));

		const auto frame = Shown(track) ? track->frameSize() : QSize();
		if (!frame.isEmpty()) {
			const auto ratio = style::DevicePixelRatio();
			const auto size = frame.scaled(
				rect.size() * ratio,
				Qt::KeepAspectRatio);
			auto image = track->frame({ .resize = size, .outer = size });
			if (mirrored) {
				image = std::move(image).mirrored(true, false);
			}
			const auto to = QSizeF(size) / ratio;
			p.save();
			p.setClipPath(path);
			p.drawImage(
				QRectF(
					rect.x() + (rect.width() - to.width()) / 2.,
					rect.y() + (rect.height() - to.height()) / 2.,
					to.width(),
					to.height()),
				image,
				QRectF(0, 0, size.width(), size.height()));
			p.restore();
		} else {
			const auto size = std::min(Px(80), rect.height() / 2);
			PaintUserpic(p, user, QRect(
				rect.x() + (rect.width() - size) / 2,
				rect.y() + (rect.height() - size) / 2,
				size,
				size));
		}
		track->markFrameShown();

		// the name in the corner
		const auto &font = st::semiboldFont;
		const auto icon = muted ? Px(20) : 0;
		const auto name = font->elided(
			user->firstName.isEmpty() ? user->name() : user->firstName,
			std::max(rect.width() - Px(40) - icon, Px(20)));
		const auto label = QRect(
			rect.x() + Px(8),
			rect.y() + rect.height() - Px(8 + 26),
			font->width(name) + Px(16) + icon,
			Px(26));
		p.setPen(Qt::NoPen);
		p.setBrush(QColor(0, 0, 0, 160));
		p.drawRoundedRect(label, Px(6), Px(6));
		if (muted) {
			PaintIcon(
				p,
				Icon::MicOff,
				QRectF(label.x() + Px(6), label.y() + Px(5), Px(16), Px(16)),
				Qt::white);
		}
		p.setPen(Qt::white);
		p.setFont(font);
		p.drawText(
			label.adjusted(Px(8) + icon, 0, 0, 0),
			int(Qt::AlignLeft | Qt::AlignVCenter),
			name);
		if (speaking > 0.) {
			auto color = kGreen;
			color.setAlphaF(speaking);
			p.setPen(QPen(color, Px(3)));
			p.setBrush(Qt::NoBrush);
			p.drawRoundedRect(
				QRectF(rect).adjusted(1.5, 1.5, -1.5, -1.5),
				radius,
				radius);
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

	void paintButtons(QPainter &p) {
		auto hq = PainterHighQualityEnabler(p);
		const auto list = buttons();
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
			const auto over = (_over == button);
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
					_call->muted() ? Icon::MicOff : Icon::Mic,
					_call->muted() ? -1 : 0);
				break;
			case Button::Camera:
				paint(
					_call->isSharingCamera() ? Icon::Camera : Icon::CameraOff,
					_call->isSharingCamera() ? 1 : 0);
				break;
			case Button::Screen:
				paint(Icon::Screen, _call->isSharingScreen() ? 1 : 0);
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

	[[nodiscard]] Button buttonAt(QPoint point) const {
		for (const auto &[button, rect] : buttons()) {
			if (rect.contains(point)) {
				return button;
			}
		}
		return Button::None;
	}
	[[nodiscard]] QString tooltip(Button button) const {
		switch (button) {
		case Button::Mic: return _call->muted()
			? Text("Включить микрофон", "Unmute")
			: Text("Отключить микрофон", "Mute");
		case Button::Camera: return _call->isSharingCamera()
			? Text("Выключить камеру", "Turn off camera")
			: Text("Включить камеру", "Turn on camera");
		case Button::Screen: return _call->isSharingScreen()
			? Text("Остановить показ экрана", "Stop sharing")
			: Text("Показать экран", "Share your screen");
		case Button::More: return Text("Ещё", "More");
		case Button::End: return _call->isIncomingWaiting()
			? Text("Отклонить", "Decline")
			: Text("Завершить", "Disconnect");
		case Button::Answer: return Text("Ответить", "Join call");
		case Button::Redial: return Text("Перезвонить", "Call again");
		case Button::None: break;
		}
		return QString();
	}
	void mouseMoveEvent(QMouseEvent *e) override {
		const auto over = buttonAt(e->pos());
		if (_over != over) {
			_over = over;
			setCursor((over != Button::None)
				? style::cur_pointer
				: style::cur_default);
			setToolTip(_call ? tooltip(over) : QString());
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
		switch (buttonAt(e->pos())) {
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
		_menu = base::make_unique_q<Ui::PopupMenu>(
			this,
			st::popupMenuWithIcons);
		const auto controller = _controller;
		_menu->addAction(
			Text("Открыть в отдельном окне", "Open in a separate window"),
			crl::guard(this, [=] {
				if (_call) {
					Core::App().calls().showInfoPanel(not_null(_call));
				}
			}),
			&st::menuIconNewWindow);
		_menu->addAction(
			Text("Настройки звука и видео", "Voice and video settings"),
			crl::guard(this, [=] {
				controller->showSettings(::Settings::CallsId());
			}),
			&st::menuIconSettings);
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

} // namespace

bool TakeCall(not_null<Call*> call) {
	if (!CordMode() || call->conferenceInvite()) {
		return false;
	}
	const auto controller = ControllerFor(call);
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

	// the call must stay reachable without the stage
	rpl::merge(
		GlassModeChanges() | rpl::filter([] {
			return !CordMode();
		}) | rpl::to_empty,
		Core::App().passcodeLockChanges() | rpl::filter(
			rpl::mappers::_1
		) | rpl::to_empty
	) | rpl::on_next([=] {
		Core::App().calls().showInfoPanel(call);
	}, call->lifetime());
	return true;
}

bool ShowCall(not_null<Call*> call) {
	if (!CordMode() || call->conferenceInvite()) {
		return false;
	}
	const auto controller = ControllerFor(call);
	if (!controller) {
		return false;
	}
	controller->window().activate();
	if (controller->activeChatCurrent().peer() != call->user()) {
		controller->showPeerHistory(call->user());
	}
	return true;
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

not_null<Ui::RpWidget*> CreateCallStage(
		not_null<QWidget*> parent,
		not_null<Window::SessionController*> controller,
		not_null<UserData*> user) {
	return Ui::CreateChild<Stage>(parent.get(), controller, user);
}

} // namespace Nano::Cord

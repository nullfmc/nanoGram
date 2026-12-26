/*
This file is part of nanoGram,
an unofficial fork of Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "nano/nano_glass.h"

#include "nano/nano_appearance.h"
#include "nano/nano_options.h"
#include "nano/nano_sections.h"

#include "data/data_changes.h"
#include "data/data_peer.h"
#include "data/data_session.h"
#include "data/data_user.h"
#include "main/main_account.h"
#include "main/main_session.h"
#include "mainwidget.h"
#include "mainwindow.h"
#include "ui/abstract_button.h"
#include "ui/chat/chat_theme.h"
#include "ui/effects/animations.h"
#include "ui/painter.h"
#include "ui/rp_widget.h"
#include "ui/ui_utility.h"
#include "ui/userpic_view.h"
#include "window/section_widget.h"
#include "window/themes/window_theme.h"
#include "window/window_controller.h"
#include "window/window_main_menu.h"
#include "window/window_session_controller.h"
#include "styles/style_basic.h"
#include "styles/style_dialogs.h"
#include "styles/style_widgets.h"

#include <QtGui/QWindow>

namespace Nano::Glass {
namespace {

struct Host {
	base::weak_ptr<Window::SessionController> controller;
	Fn<void(QImage &image, QRect area)> paint;
};

[[nodiscard]] base::flat_map<not_null<QWidget*>, Host> &Hosts() {
	static auto result = base::flat_map<not_null<QWidget*>, Host>();
	return result;
}

[[nodiscard]] bool Dark() {
	return st::windowBg->c.lightness() < 128;
}

[[nodiscard]] double Scaled(double value) {
	return value * style::Scale() / 100.;
}

// Traced from the macOS app, centered at zero, 5.13 units for a point.
[[nodiscard]] const QPainterPath &ContactsIcon() {
	static const auto result = [] {
		auto circle = QPainterPath();
		circle.addEllipse(QPointF(203, 154), 66, 66);
		auto hole = QPainterPath();
		hole.addEllipse(QPointF(202.5, 139), 20, 20);
		hole.moveTo(162, 195);
		hole.cubicTo(170, 180, 185, 174, 203, 174);
		hole.cubicTo(221, 174, 236, 180, 244, 195);
		hole.cubicTo(233, 205, 219, 211, 203, 211);
		hole.cubicTo(187, 211, 173, 205, 162, 195);
		hole.closeSubpath();
		return circle.subtracted(hole).translated(-203, -154);
	}();
	return result;
}

[[nodiscard]] const QPainterPath &CallsIcon() {
	static const auto result = [] {
		auto path = QPainterPath();
		path.moveTo(540, 96);
		path.cubicTo(551, 91, 558, 93, 563, 102);
		path.lineTo(571, 119);
		path.cubicTo(574, 127, 571, 134, 564, 141);
		path.cubicTo(558, 147, 558, 151, 562, 157);
		path.cubicTo(570, 169, 580, 178, 591, 183);
		path.cubicTo(596, 185, 599, 183, 603, 178);
		path.cubicTo(609, 171, 615, 170, 623, 173);
		path.lineTo(643, 182);
		path.cubicTo(650, 186, 651, 192, 647, 199);
		path.cubicTo(640, 212, 630, 217, 616, 215);
		path.cubicTo(575, 208, 536, 170, 528, 128);
		path.cubicTo(526, 114, 529, 102, 540, 96);
		path.closeSubpath();
		return path.translated(-588, -154);
	}();
	return result;
}

[[nodiscard]] const QPainterPath &ChatsIcon() {
	static const auto result = [] {
		auto big = QPainterPath();
		big.addEllipse(QPointF(957, 139), 57, 53);
		auto bigTail = QPainterPath();
		bigTail.moveTo(922, 172);
		bigTail.cubicTo(927, 186, 922, 196, 913, 202);
		bigTail.cubicTo(927, 205, 940, 200, 950, 188);
		bigTail.closeSubpath();
		auto small = QPainterPath();
		small.addEllipse(QPointF(1001, 157), 52, 48);
		auto smallTail = QPainterPath();
		smallTail.moveTo(1030, 188);
		smallTail.cubicTo(1028, 200, 1032, 210, 1039, 217);
		smallTail.cubicTo(1024, 219, 1010, 213, 1002, 202);
		smallTail.closeSubpath();
		auto cut = QPainterPath();
		cut.addEllipse(QPointF(957, 139), 67, 63);
		return big.united(bigTail).united(
			small.united(smallTail).subtracted(cut)
		).translated(-976, -152);
	}();
	return result;
}

void PaintIosPetals(
		QPainter &p,
		QPointF center,
		double size,
		QColor color,
		crl::time now) {
	constexpr auto kPetals = 8;
	constexpr auto kPeriod = 800;
	const auto turn = (now % kPeriod) / double(kPeriod) * kPetals;
	const auto width = size * 0.115;
	p.setPen(Qt::NoPen);
	for (auto i = 0; i != kPetals; ++i) {
		const auto behind = std::fmod(turn - i + kPetals, double(kPetals));
		color.setAlphaF(0.2 + 0.65 * std::pow(1. - behind / kPetals, 1.6));
		p.save();
		p.translate(center);
		p.rotate(i * 360. / kPetals);
		p.setBrush(color);
		p.drawRoundedRect(
			QRectF(-width / 2., -size / 2., width, size * 0.27),
			width / 2.,
			width / 2.);
		p.restore();
	}
}

void PaintMaterialShape(
		QPainter &p,
		QPointF center,
		double size,
		QColor color,
		crl::time now) {
	// the expressive indicator: one shape flows to the next while turning
	struct Shape {
		int petals = 0;
		double depth = 0.;
	};
	static constexpr auto kShapes = std::array{
		Shape{ 9, 0.075 },
		Shape{ 5, 0.09 },
		Shape{ 2, 0.17 },
		Shape{ 8, 0.12 },
		Shape{ 4, 0.12 },
		Shape{ 3, 0.08 },
	};
	constexpr auto kStep = 650;
	constexpr auto kPoints = 144;
	const auto step = now / kStep;
	const auto t = (now % kStep) / double(kStep);
	const auto spring = 1. - std::exp(-7. * t) * std::cos(7. * t);
	const auto from = kShapes[step % kShapes.size()];
	const auto to = kShapes[(step + 1) % kShapes.size()];
	const auto turn = (step + spring) * 90. + (now % 4666) * 360. / 4666.;
	auto path = QPainterPath();
	for (auto i = 0; i != kPoints; ++i) {
		const auto angle = 2. * M_PI * i / kPoints;
		const auto wave = [&](Shape shape) {
			return (1. + shape.depth * std::cos(shape.petals * angle))
				/ (1. + shape.depth);
		};
		const auto r = (size / 2.)
			* (wave(from) * (1. - spring) + wave(to) * spring);
		const auto point = QPointF(r * std::sin(angle), -r * std::cos(angle));
		if (i) {
			path.lineTo(point);
		} else {
			path.moveTo(point);
		}
	}
	path.closeSubpath();
	p.save();
	p.translate(center);
	p.rotate(std::fmod(turn, 360.));
	p.setPen(Qt::NoPen);
	p.setBrush(color);
	p.drawPath(path);
	p.restore();
}

class TabBar final : public Ui::RpWidget {
public:
	TabBar(
		not_null<QWidget*> parent,
		not_null<Window::SessionController*> controller);

private:
	static constexpr auto kContacts = 0;
	static constexpr auto kCalls = 1;
	static constexpr auto kChats = 2;
	static constexpr auto kSettings = 3;
	static constexpr auto kCount = 4;

	void paintEvent(QPaintEvent *e) override;
	void resizeEvent(QResizeEvent *e) override;
	void mousePressEvent(QMouseEvent *e) override;
	void mouseMoveEvent(QMouseEvent *e) override;
	void mouseReleaseEvent(QMouseEvent *e) override;
	void contextMenuEvent(QContextMenuEvent *e) override;

	[[nodiscard]] QRectF cell(int index) const;
	[[nodiscard]] QRectF place(int index) const;
	[[nodiscard]] int indexAt(QPointF point) const;
	void open(int index);
	void setActive(int index);
	void run();
	void invalidate();
	void prepare();
	void paintContent(QPainter &p, bool lit);
	void paintBadge(QPainter &p, QPointF center, int count, bool muted);

	const not_null<Window::SessionController*> _controller;
	Ui::PeerUserpicView _userpicView;
	QImage _calm;
	QImage _lit;
	LensMotion _lens;
	Ui::Animations::Basic _animation;
	crl::time _last = 0;
	int _active = kChats;
	int _pressed = -1;
	bool _dragging = false;
	QPointF _pressPoint;
	double _grab = 0.;

};

TabBar::TabBar(
	not_null<QWidget*> parent,
	not_null<Window::SessionController*> controller)
: RpWidget(parent)
, _controller(controller)
, _animation([=](crl::time now) {
	const auto passed = _last ? (now - _last) : crl::time(8);
	_last = now;
	const auto alive = _lens.step(passed / 1000.);
	update();
	return alive;
}) {
	setAttribute(Qt::WA_OpaquePaintEvent);
	setMouseTracking(true);

	const auto session = &controller->session();
	rpl::merge(
		style::PaletteChanged(),
		session->data().unreadBadgeChanges(),
		session->downloaderTaskFinished(),
		session->changes().peerUpdates(
			session->user(),
			Data::PeerUpdate::Flag::Photo) | rpl::to_empty,
		Window::OtherAccountsUnreadState(
			&session->account()) | rpl::to_empty
	) | rpl::on_next([=] {
		invalidate();
	}, lifetime());

	controller->activeChatValue(
	) | rpl::on_next([=](const Dialogs::Key &key) {
		if (key) {
			setActive(kChats);
		}
	}, lifetime());
}

QRectF TabBar::cell(int index) const {
	const auto part = width() / double(kCount);
	return { index * part, 0., part, double(height()) };
}

QRectF TabBar::place(int index) const {
	const auto center = cell(index).center();
	const auto w = std::min(Scaled(66), width() / double(kCount) - 4.);
	const auto h = Scaled(42);
	return { center.x() - w / 2., center.y() - h / 2., w, h };
}

int TabBar::indexAt(QPointF point) const {
	return rect().contains(point.toPoint())
		? std::clamp(int(point.x() * kCount / width()), 0, kCount - 1)
		: -1;
}

void TabBar::invalidate() {
	_calm = _lit = QImage();
	update();
}

void TabBar::resizeEvent(QResizeEvent *e) {
	_lens.jump(place(_active));
	invalidate();
}

void TabBar::run() {
	if (!_animation.animating()) {
		_last = 0;
		_animation.start();
	}
}

void TabBar::setActive(int index) {
	if (_active == index) {
		return;
	}
	_active = index;
	_lens.moveTo(place(index));
	run();
}

void TabBar::open(int index) {
	const auto was = _active;
	setActive(index);
	_lens.moveTo(place(index));
	run();
	switch (index) {
	case kContacts: ShowContactsSection(_controller); break;
	case kCalls: ShowCallsSection(_controller); break;
	case kChats:
		if (was != kChats) {
			_controller->clearSectionStack();
		}
		break;
	case kSettings: _controller->showSettings(); break;
	}
}

void TabBar::paintBadge(QPainter &p, QPointF center, int count, bool muted) {
	const auto text = (count > 999)
		? u"999+"_q
		: QString::number(count);
	auto font = st::semiboldFont->f;
	font.setPixelSize(int(Scaled(11)));
	const auto height = Scaled(18);
	const auto width = std::max(
		height,
		QFontMetricsF(font).horizontalAdvance(text) + Scaled(9));
	const auto area = QRectF(
		std::min(
			center.x() - height / 2.,
			this->width() - width - Scaled(2)),
		center.y() - height / 2.,
		width,
		height);
	p.setPen(Qt::NoPen);
	p.setBrush(muted ? st::dialogsUnreadBgMuted->c : QColor(255, 26, 38));
	p.drawRoundedRect(area, height / 2., height / 2.);
	p.setPen(Qt::white);
	p.setFont(font);
	p.drawText(area, Qt::AlignCenter, text);
}

void TabBar::paintContent(QPainter &p, bool lit) {
	const auto session = &_controller->session();
	p.fillRect(rect(), st::dialogsBg);
	auto line = st::windowSubTextFg->c;
	line.setAlphaF(0.2);
	p.fillRect(QRectF(0., 0., width(), 1.), line);

	auto hq = PainterHighQualityEnabler(p);
	const auto color = lit ? st::windowBgActive->c : st::windowSubTextFg->c;
	const auto scale = Scaled(1. / 5.13);
	const auto icons = std::array{
		&ContactsIcon(),
		&CallsIcon(),
		&ChatsIcon(),
	};
	for (auto i = 0; i != int(icons.size()); ++i) {
		p.save();
		p.translate(cell(i).center());
		p.scale(scale, scale);
		p.setPen(Qt::NoPen);
		p.setBrush(color);
		p.drawPath(*icons[i]);
		p.restore();
	}
	const auto size = int(Scaled(30));
	const auto self = cell(kSettings).center();
	p.drawImage(
		QRectF(self.x() - size / 2., self.y() - size / 2., size, size),
		PeerData::GenerateUserpicImage(
			session->user(),
			_userpicView,
			size * style::DevicePixelRatio()));

	const auto shift = QPointF(Scaled(11), -Scaled(11));
	if (const auto count = session->data().unreadBadge()) {
		paintBadge(
			p,
			cell(kChats).center() + shift,
			count,
			session->data().unreadBadgeMuted());
	}
	const auto others = Window::OtherAccountsUnreadStateCurrent(
		&session->account());
	if (others.count > 0) {
		paintBadge(p, self + shift, others.count, others.allMuted);
	}
}

void TabBar::prepare() {
	const auto ratio = style::DevicePixelRatio();
	const auto make = [&](bool lit) {
		auto result = QImage(
			size() * ratio,
			QImage::Format_ARGB32_Premultiplied);
		result.setDevicePixelRatio(ratio);
		auto p = QPainter(&result);
		paintContent(p, lit);
		return result;
	};
	_calm = make(false);
	_lit = make(true);
}

void TabBar::paintEvent(QPaintEvent *e) {
	if (_calm.isNull()) {
		prepare();
	}
	auto p = QPainter(this);
	p.drawImage(0, 0, _calm);

	// at rest a calm pill, lifted it is a drop of clear glass
	const auto lift = _lens.lifted();
	const auto dark = Dark();
	auto material = Material();
	material.blur = 0.;
	material.band = Scaled(9. + 7. * lift);
	material.shift = Scaled(15.) * lift;
	material.magnify = 1. + 0.12 * lift;
	material.dispersion = 0.08 * lift;
	material.saturation = 1. + 0.1 * lift;
	material.rim = (dark ? 0.3 : 0.5) + 0.45 * lift;
	material.shadow = 0.03 + 0.17 * lift;
	material.tint = dark ? QColor(255, 255, 255) : QColor(20, 40, 70);
	material.tint.setAlphaF((dark ? 0.10 : 0.07) * (1. - lift) + 0.015);
	const auto glass = Render(_lit, _lens.rect(), material);
	p.drawImage(glass.position, glass.image);
}

void TabBar::mousePressEvent(QMouseEvent *e) {
	if (e->button() != Qt::LeftButton) {
		return;
	}
	_pressPoint = e->position();
	_pressed = indexAt(_pressPoint);
	_dragging = false;
	_grab = _pressPoint.x() - _lens.rect().center().x();
	if (_pressed == _active) {
		_lens.hold(true);
		run();
	}
}

void TabBar::mouseMoveEvent(QMouseEvent *e) {
	setCursor(style::cur_pointer);
	if (_pressed < 0) {
		return;
	}
	const auto x = e->position().x();
	if (!_dragging
		&& _pressed == _active
		&& std::abs(x - _pressPoint.x()) > Scaled(4)) {
		_dragging = true;
	}
	if (_dragging) {
		auto rect = place(0);
		rect.moveCenter({
			std::clamp(
				x - _grab,
				rect.center().x(),
				place(kCount - 1).center().x()),
			rect.center().y() });
		_lens.moveTo(rect);
		run();
	}
}

void TabBar::mouseReleaseEvent(QMouseEvent *e) {
	if (_pressed < 0 || e->button() != Qt::LeftButton) {
		return;
	}
	_lens.hold(false);
	const auto x = e->position().x();
	const auto index = _dragging
		? std::clamp(int((x - _grab) * kCount / width()), 0, kCount - 1)
		: indexAt(e->position());
	const auto same = _dragging && (index == _active);
	_pressed = -1;
	_dragging = false;
	run();
	if (same) {
		_lens.moveTo(place(index));
	} else if (index >= 0) {
		open(index);
	} else {
		_lens.moveTo(place(_active));
	}
}

void TabBar::contextMenuEvent(QContextMenuEvent *e) {
	if (indexAt(QPointF(e->pos())) == kSettings) {
		_controller->widget()->showMainMenu();
	}
}

class Header final : public Ui::RpWidget {
public:
	Header(
		not_null<QWidget*> parent,
		not_null<Window::SessionController*> controller,
		Fn<void()> compose);

private:
	enum class Part {
		None,
		Close,
		Minimize,
		Maximize,
		Theme,
		Compose,
	};

	void paintEvent(QPaintEvent *e) override;
	void mousePressEvent(QMouseEvent *e) override;
	void mouseMoveEvent(QMouseEvent *e) override;
	void mouseReleaseEvent(QMouseEvent *e) override;
	void mouseDoubleClickEvent(QMouseEvent *e) override;
	void leaveEventHook(QEvent *e) override;

	[[nodiscard]] QPointF center(Part part) const;
	[[nodiscard]] Part partAt(QPointF point) const;
	[[nodiscard]] bool narrow() const;
	void toggleMaximized();

	const not_null<Window::SessionController*> _controller;
	const Fn<void()> _compose;
	Part _over = Part::None;
	Part _pressed = Part::None;
	bool _moveReady = false;
	QPointF _pressPoint;

};

Header::Header(
	not_null<QWidget*> parent,
	not_null<Window::SessionController*> controller,
	Fn<void()> compose)
: RpWidget(parent)
, _controller(controller)
, _compose(std::move(compose)) {
	setMouseTracking(true);
	style::PaletteChanged() | rpl::on_next([=] { update(); }, lifetime());
}

bool Header::narrow() const {
	return width() < Scaled(200);
}

QPointF Header::center(Part part) const {
	const auto y = height() / 2. + Scaled(1);
	const auto left = narrow() ? (width() / 2. - Scaled(20)) : Scaled(19);
	switch (part) {
	case Part::Close: return { left, y };
	case Part::Minimize: return { left + Scaled(20), y };
	case Part::Maximize: return { left + Scaled(40), y };
	case Part::Theme: return { width() - Scaled(56), y };
	case Part::Compose: return { width() - Scaled(24), y };
	}
	return {};
}

Header::Part Header::partAt(QPointF point) const {
	for (const auto part : {
		Part::Close,
		Part::Minimize,
		Part::Maximize,
		Part::Theme,
		Part::Compose,
	}) {
		const auto light = (part <= Part::Maximize);
		if (!light && narrow()) {
			continue;
		}
		const auto delta = point - center(part);
		if (std::hypot(delta.x(), delta.y()) < Scaled(light ? 10 : 15)) {
			return part;
		}
	}
	return Part::None;
}

void Header::toggleMaximized() {
	const auto top = window();
	top->setWindowState(top->windowState() ^ Qt::WindowMaximized);
}

void Header::paintEvent(QPaintEvent *e) {
	auto p = QPainter(this);
	auto hq = PainterHighQualityEnabler(p);
	p.setPen(Qt::NoPen);
	const auto lights = std::array{
		std::pair(Part::Close, QColor(0xff, 0x4b, 0x5a)),
		std::pair(Part::Minimize, QColor(0xff, 0xbd, 0x03)),
		std::pair(Part::Maximize, QColor(0x06, 0xc8, 0x44)),
	};
	const auto marks = (_over >= Part::Close && _over <= Part::Maximize);
	for (const auto &[part, color] : lights) {
		const auto c = center(part);
		p.setPen(Qt::NoPen);
		p.setBrush((_pressed == part) ? color.darker(125) : color);
		p.drawEllipse(c, Scaled(6.5), Scaled(6.5));
		if (!marks) {
			continue;
		}
		p.setPen(QPen(QColor(0, 0, 0, 150), Scaled(1.3), Qt::SolidLine, Qt::RoundCap));
		const auto s = Scaled(2.6);
		if (part == Part::Close) {
			p.drawLine(c + QPointF(-s, -s), c + QPointF(s, s));
			p.drawLine(c + QPointF(-s, s), c + QPointF(s, -s));
		} else {
			p.drawLine(c + QPointF(-s, 0), c + QPointF(s, 0));
			if (part == Part::Maximize) {
				p.drawLine(c + QPointF(0, -s), c + QPointF(0, s));
			}
		}
	}
	if (narrow()) {
		return;
	}
	p.setPen(st::windowFg);
	p.setFont(st::semiboldFont);
	p.drawText(
		QRectF(rect()).translated(0, Scaled(1)),
		Qt::AlignCenter,
		u"nanoGram"_q);

	const auto button = [&](Part part, const QPainterPath &path) {
		const auto c = center(part);
		if (_over == part) {
			auto layer = st::windowBgActive->c;
			layer.setAlphaF((_pressed == part) ? 0.2 : 0.1);
			p.setPen(Qt::NoPen);
			p.setBrush(layer);
			p.drawEllipse(c, Scaled(15), Scaled(15));
		}
		p.save();
		p.translate(c);
		p.scale(Scaled(1), Scaled(1));
		p.setBrush(Qt::NoBrush);
		p.setPen(QPen(
			st::windowBgActive->c,
			1.6,
			Qt::SolidLine,
			Qt::RoundCap,
			Qt::RoundJoin));
		p.drawPath(path);
		p.restore();
	};
	auto moon = QPainterPath();
	moon.moveTo(1, -7.5);
	moon.cubicTo(-3, -2, 1, 5, 8, 3);
	moon.cubicTo(5, 10, -7, 9, -8, 1);
	moon.cubicTo(-8, -4, -4, -8, 1, -7.5);
	button(Part::Theme, moon);
	auto compose = QPainterPath();
	compose.moveTo(2, -7);
	compose.lineTo(-5, -7);
	compose.quadTo(-7, -7, -7, -5);
	compose.lineTo(-7, 5);
	compose.quadTo(-7, 7, -5, 7);
	compose.lineTo(5, 7);
	compose.quadTo(7, 7, 7, 5);
	compose.lineTo(7, -2);
	compose.moveTo(-2, 2);
	compose.lineTo(8, -8);
	button(Part::Compose, compose);
}

void Header::mousePressEvent(QMouseEvent *e) {
	if (e->button() != Qt::LeftButton) {
		return;
	}
	_pressPoint = e->position();
	_pressed = partAt(_pressPoint);
	_moveReady = (_pressed == Part::None);
	update();
}

void Header::mouseMoveEvent(QMouseEvent *e) {
	const auto over = partAt(e->position());
	if (_over != over) {
		_over = over;
		setCursor((over == Part::None)
			? style::cur_default
			: style::cur_pointer);
		update();
	}
	const auto delta = e->position() - _pressPoint;
	if (_moveReady && std::hypot(delta.x(), delta.y()) > 3.) {
		_moveReady = false;
		if (const auto handle = window()->windowHandle()) {
			handle->startSystemMove();
		}
	}
}

void Header::mouseReleaseEvent(QMouseEvent *e) {
	const auto pressed = std::exchange(_pressed, Part::None);
	_moveReady = false;
	update();
	if (pressed == Part::None || partAt(e->position()) != pressed) {
		return;
	}
	const auto top = window();
	switch (pressed) {
	case Part::Close: top->close(); break;
	case Part::Minimize:
		top->setWindowState(top->windowState() | Qt::WindowMinimized);
		break;
	case Part::Maximize: toggleMaximized(); break;
	case Part::Theme:
		ToggleDarkThemeSmooth(&_controller->window());
		break;
	case Part::Compose: _compose(); break;
	}
}

void Header::mouseDoubleClickEvent(QMouseEvent *e) {
	if (e->button() == Qt::LeftButton
		&& partAt(e->position()) == Part::None) {
		_moveReady = false;
		toggleMaximized();
	}
}

void Header::leaveEventHook(QEvent *e) {
	_over = Part::None;
	update();
}

class CardFrame final : public Ui::RpWidget {
public:
	CardFrame(
		not_null<QWidget*> parent,
		not_null<Window::SessionController*> controller);

private:
	void paintEvent(QPaintEvent *e) override;
	void resizeEvent(QResizeEvent *e) override;
	[[nodiscard]] QRect card() const;

	const not_null<Window::SessionController*> _controller;
	rpl::lifetime _themeLifetime;

};

CardFrame::CardFrame(
	not_null<QWidget*> parent,
	not_null<Window::SessionController*> controller)
: RpWidget(parent)
, _controller(controller) {
	setAttribute(Qt::WA_TransparentForMouseEvents);
	const auto follow = [=] {
		update();
		// the theme of the chat is set a bit later than the chat itself
		crl::on_main(this, [=] {
			_themeLifetime = _controller->currentChatTheme(
			)->repaintBackgroundRequests() | rpl::on_next([=] {
				update();
			});
			update();
		});
	};
	rpl::merge(
		controller->activeChatValue() | rpl::to_empty,
		style::PaletteChanged(),
		Window::Theme::Background()->updates() | rpl::to_empty
	) | rpl::on_next(follow, lifetime());
}

QRect CardFrame::card() const {
	const auto margin = CardMargin();
	return rect().marginsRemoved({ margin, margin, margin / 2, margin });
}

void CardFrame::resizeEvent(QResizeEvent *e) {
	// only the outside and the corners, the list below scrolls freely
	const auto inner = card();
	const auto radius = CardRadius();
	setMask(QRegion(rect())
		- inner.marginsRemoved({ radius, 0, radius, 0 })
		- inner.marginsRemoved({ 0, radius, 0, radius }));
}

void CardFrame::paintEvent(QPaintEvent *e) {
	auto p = QPainter(this);
	auto hq = PainterHighQualityEnabler(p);
	const auto inner = QRectF(card());
	const auto radius = double(CardRadius());
	auto outside = QPainterPath();
	outside.addRect(QRectF(rect()));
	auto rounded = QPainterPath();
	rounded.addRoundedRect(inner, radius, radius);

	const auto ratio = style::DevicePixelRatio();
	auto wall = QImage(
		size() * ratio,
		QImage::Format_ARGB32_Premultiplied);
	wall.setDevicePixelRatio(ratio);
	wall.fill(Qt::black);
	{
		auto q = QPainter(&wall);
		PaintWallpaper(q, _controller, this, rect());
		auto shadow = PainterHighQualityEnabler(q);
		q.setPen(Qt::NoPen);
		q.setBrush(QColor(0, 0, 0, 7));
		for (auto i = 6; i > 0; --i) {
			q.drawRoundedRect(
				inner.adjusted(-i, -i + 1, i, i + 1),
				radius + i,
				radius + i);
		}
	}
	auto brush = QBrush(wall);
	brush.setTransform(QTransform::fromScale(1. / ratio, 1. / ratio));
	p.fillPath(outside.subtracted(rounded), brush);
	p.setBrush(Qt::NoBrush);
	p.setPen(QPen(QColor(255, 255, 255, Dark() ? 26 : 130), 1.));
	p.drawRoundedRect(inner.adjusted(0.5, 0.5, -0.5, -0.5), radius, radius);
}

} // namespace

Material BarMaterial() {
	auto result = Material();
	const auto dark = Dark();
	result.tint = dark ? QColor(20, 24, 30, 150) : QColor(255, 255, 255, 165);
	result.rim = dark ? 0.42 : 0.75;
	result.blur = 3.;
	result.shadow = 0.1;
	return result;
}

void PaintWallpaper(
		QPainter &p,
		not_null<Window::SessionController*> controller,
		not_null<QWidget*> widget,
		QRect area) {
	const auto content = controller->widget()->sessionContent();
	if (!content) {
		return;
	}
	const auto theme = controller->currentChatTheme();
	const auto shift = content->isAncestorOf(widget)
		? widget->mapTo(content, QPoint())
		: QPoint();
	p.save();
	p.translate(-shift);
	Window::SectionWidget::PaintBackground(
		p,
		theme,
		content->size(),
		area.translated(shift),
		false);
	p.restore();
}

void RegisterHost(
		not_null<Ui::RpWidget*> host,
		not_null<Window::SessionController*> controller,
		Fn<void(QImage &image, QRect area)> paint) {
	const auto raw = static_cast<QWidget*>(host.get());
	Hosts()[raw] = Host{ base::make_weak(controller), std::move(paint) };
	host->lifetime().add([=] { Hosts().remove(raw); });
}

QImage Backdrop(
		not_null<Window::SessionController*> controller,
		not_null<QWidget*> widget,
		QRect area) {
	const auto ratio = style::DevicePixelRatio();
	auto result = QImage(
		area.size() * ratio,
		QImage::Format_ARGB32_Premultiplied);
	result.setDevicePixelRatio(ratio);
	result.fill(st::windowBg->c);
	{
		auto p = QPainter(&result);
		p.translate(-area.topLeft());
		PaintWallpaper(p, controller, widget, area);
	}
	auto parent = widget.get();
	while (parent) {
		const auto i = Hosts().find(not_null(parent));
		if (i != end(Hosts())) {
			auto content = QImage(
				area.size() * ratio,
				QImage::Format_ARGB32_Premultiplied);
			content.setDevicePixelRatio(ratio);
			content.fill(Qt::transparent);
			i->second.paint(
				content,
				area.translated(widget->mapTo(parent, QPoint())));
			auto p = QPainter(&result);
			p.setOpacity(0.62); // fades under the bars
			p.drawImage(0, 0, content);
			break;
		}
		parent = parent->parentWidget();
	}
	return result;
}

QImage Backdrop(not_null<QWidget*> widget, QRect area) {
	auto parent = widget.get();
	while (parent) {
		const auto i = Hosts().find(not_null(parent));
		if (i != end(Hosts())) {
			const auto controller = i->second.controller.get();
			return controller
				? Backdrop(controller, widget, area)
				: QImage();
		}
		parent = parent->parentWidget();
	}
	return QImage();
}

void PaintGlass(
		QPainter &p,
		const QImage &backdrop,
		const std::vector<QRectF> &shapes,
		const Material &material) {
	for (const auto &shape : shapes) {
		const auto glass = Render(backdrop, shape, material);
		if (!glass.image.isNull()) {
			p.drawImage(glass.position, glass.image);
		}
	}
}

void PaintBar(
		QPainter &p,
		not_null<Window::SessionController*> controller,
		not_null<QWidget*> widget,
		QRect area) {
	if (area.isEmpty()) {
		return;
	}
	const auto backdrop = Backdrop(controller, widget, area);
	const auto side = style::ConvertScale(8);
	const auto skip = style::ConvertScale(3);
	p.save();
	p.translate(area.topLeft());
	p.drawImage(0, 0, backdrop);
	PaintGlass(
		p,
		backdrop,
		{ QRectF(QRect(QPoint(), area.size()).marginsRemoved(
			{ side, skip, side, skip })) },
		BarMaterial());
	p.restore();
}

bool PaintFrosted(QPainter &p, not_null<QWidget*> widget, QRect area) {
	const auto controller = [&]() -> Window::SessionController* {
		for (const auto &[host, entry] : Hosts()) {
			if (host->window() == widget->window()) {
				return entry.controller.get();
			}
		}
		return nullptr;
	}();
	const auto content = controller
		? controller->widget()->sessionContent()
		: nullptr;
	if (!content || !content->isAncestorOf(widget)) {
		return false;
	}
	constexpr auto kPart = 8;
	struct Cache {
		QImage image;
		QSize size;
		int palette = 0;
		QString paper;
		const void *theme = nullptr;
	};
	static auto cache = Cache();
	const auto size = content->size();
	const auto paper = Window::Theme::Background()->paper().key();
	const auto theme = controller->currentChatTheme().get();
	if (cache.image.isNull()
		|| cache.size != size
		|| cache.palette != style::PaletteVersion()
		|| cache.paper != paper
		|| cache.theme != theme) {
		auto full = QImage(size, QImage::Format_ARGB32_Premultiplied);
		full.fill(st::windowBg->c);
		{
			auto q = QPainter(&full);
			PaintWallpaper(q, controller, content, QRect(QPoint(), size));
		}
		auto small = Blurred(full.scaled(
			std::max(size.width() / kPart, 1),
			std::max(size.height() / kPart, 1),
			Qt::IgnoreAspectRatio,
			Qt::SmoothTransformation), 6.);
		auto q = QPainter(&small);
		q.fillRect(small.rect(), Dark()
			? QColor(16, 19, 23, 190)
			: QColor(243, 246, 249, 165));
		q.end();
		cache = Cache{ small, size, style::PaletteVersion(), paper, theme };
	}
	const auto from = widget->mapTo(content, QPoint()) + area.topLeft();
	const auto sx = cache.image.width() / double(size.width());
	const auto sy = cache.image.height() / double(size.height());
	p.save();
	p.setRenderHint(QPainter::SmoothPixmapTransform);
	p.drawImage(QRectF(area), cache.image, QRectF(
		from.x() * sx,
		from.y() * sy,
		area.width() * sx,
		area.height() * sy));
	p.restore();
	return true;
}

bool PaintFrostedBar(QPainter &p, not_null<QWidget*> widget, QRect area) {
	const auto ratio = style::DevicePixelRatio();
	auto backdrop = QImage(
		area.size() * ratio,
		QImage::Format_ARGB32_Premultiplied);
	backdrop.setDevicePixelRatio(ratio);
	{
		auto q = QPainter(&backdrop);
		q.translate(-area.topLeft());
		if (!PaintFrosted(q, widget, area)) {
			return false;
		}
	}
	const auto side = style::ConvertScale(8);
	const auto skip = style::ConvertScale(4);
	p.save();
	p.translate(area.topLeft());
	p.drawImage(0, 0, backdrop);
	PaintGlass(
		p,
		backdrop,
		{ QRectF(QRect(QPoint(), area.size()).marginsRemoved(
			{ side, skip, side, skip })) },
		BarMaterial());
	p.restore();
	return true;
}

int HeaderHeight() {
	return style::ConvertScale(38);
}

int TabBarHeight() {
	return style::ConvertScale(52);
}

int CardMargin() {
	return style::ConvertScale(8);
}

int CardRadius() {
	return style::ConvertScale(18);
}

not_null<Ui::RpWidget*> CreateHeader(
		not_null<QWidget*> parent,
		not_null<Window::SessionController*> controller,
		Fn<void()> compose) {
	return Ui::CreateChild<Header>(
		parent.get(),
		controller,
		std::move(compose));
}

not_null<Ui::RpWidget*> CreateTabBar(
		not_null<QWidget*> parent,
		not_null<Window::SessionController*> controller) {
	return Ui::CreateChild<TabBar>(parent.get(), controller);
}

not_null<Ui::RpWidget*> CreateCardFrame(
		not_null<QWidget*> parent,
		not_null<Window::SessionController*> controller) {
	return Ui::CreateChild<CardFrame>(parent.get(), controller);
}

void PaintSpinner(
		QPainter &p,
		QPointF center,
		double size,
		QColor color,
		crl::time now,
		bool glass) {
	auto hq = PainterHighQualityEnabler(p);
	if (glass) {
		PaintIosPetals(p, center, size, color, now);
	} else {
		PaintMaterialShape(p, center, size, color, now);
	}
}

QRect LoadingRect(QRect inside) {
	const auto size = style::ConvertScale(112);
	return QRect(
		inside.x() + (inside.width() - size) / 2,
		inside.y() + (inside.height() - size) / 2,
		size,
		size);
}

void PaintLoading(
		QPainter &p,
		not_null<Window::SessionController*> controller,
		not_null<QWidget*> widget,
		QRect inside,
		crl::time since) {
	const auto now = crl::now();
	const auto shown = std::clamp((now - since - 120) / 180., 0., 1.);
	if (shown <= 0.) {
		return; // most chats open faster
	}
	const auto area = LoadingRect(inside);
	const auto side = Scaled(76);
	const auto shape = QRectF(
		(area.width() - side) / 2.,
		(area.height() - side) / 2.,
		side,
		side);
	auto material = BarMaterial();
	material.blur = 9.;
	material.radius = GlassMode() ? Scaled(22) : -1.;
	p.save();
	p.setOpacity(shown);
	p.translate(area.topLeft());
	PaintGlass(p, Backdrop(controller, widget, area), { shape }, material);
	PaintSpinner(
		p,
		shape.center(),
		Scaled(GlassMode() ? 34 : 40),
		GlassMode() ? st::windowSubTextFg->c : st::windowBgActive->c,
		now,
		GlassMode());
	p.restore();
}

// Three dots jump one after another, each one flattens on landing.
void PaintCordLoader(QPainter &p, QPointF center, crl::time now) {
	auto hq = PainterHighQualityEnabler(p);
	p.setPen(Qt::NoPen);
	p.setBrush(CordPalette().accent);
	const auto radius = Scaled(9);
	for (auto i = 0; i != 3; ++i) {
		const auto phase = std::fmod((now + 900 - i * 130) / 900., 1.);
		const auto jump = (phase < 0.5) ? std::sin(phase * 2 * M_PI) : 0.;
		const auto flat = (phase >= 0.5 && phase < 0.68)
			? std::sin((phase - 0.5) / 0.18 * M_PI) * 0.22
			: 0.;
		p.drawEllipse(
			QPointF(
				center.x() + (i - 1) * radius * 3.1,
				center.y() - jump * radius * 2.4 + flat * radius),
			radius * (1. + flat),
			radius * (1. - flat));
	}
}

void SwitchDesign(
		not_null<Window::SessionController*> controller,
		Design design) {
	static auto busy = false;
	if (busy || CurrentDesign() == design) {
		return;
	}
	const auto glass = (design == Design::Glass);
	const auto cord = (design == Design::Cord);
	busy = true;

	const auto window = controller->widget();
	struct State {
		QImage sharp;
		QImage blurred;
		Ui::Animations::Basic animation;
		crl::time started = 0;
		crl::time leaving = 0;
		bool changed = false;
	};
	const auto overlay = Ui::CreateChild<Ui::RpWidget>(window.get());
	const auto state = overlay->lifetime().make_state<State>();
	overlay->lifetime().add([] { busy = false; });
	const auto grab = [=] {
		const auto snapshot = Ui::GrabWidget(window).toImage();
		const auto ratio = snapshot.devicePixelRatio();
		state->sharp = snapshot;
		auto small = snapshot.scaled(
			snapshot.size() / 4,
			Qt::IgnoreAspectRatio,
			Qt::SmoothTransformation);
		small.setDevicePixelRatio(1.);
		state->blurred = Blurred(small, 5. * ratio);
	};
	grab();

	constexpr auto kIn = crl::time(260);
	constexpr auto kHold = crl::time(1150);
	constexpr auto kOut = crl::time(380);
	overlay->paintRequest() | rpl::on_next([=] {
		const auto now = crl::now();
		const auto in = std::clamp(
			(now - state->started) / double(kIn),
			0.,
			1.);
		const auto out = state->leaving
			? std::clamp((now - state->leaving) / double(kOut), 0., 1.)
			: 0.;
		auto p = QPainter(overlay);
		if (!state->changed) {
			p.drawImage(0, 0, state->sharp);
		}
		p.setRenderHint(QPainter::SmoothPixmapTransform);
		p.setOpacity(in * (1. - out));
		p.drawImage(QRectF(overlay->rect()), state->blurred);
		auto veil = st::windowBg->c;
		veil.setAlphaF(0.28);
		p.fillRect(overlay->rect(), veil);
		if (cord) {
			PaintCordLoader(
				p,
				QRectF(overlay->rect()).center(),
				now - state->started);
			return;
		}
		PaintSpinner(
			p,
			QRectF(overlay->rect()).center(),
			Scaled(glass ? 44 : 56),
			glass ? st::windowFg->c : st::windowBgActive->c,
			now - state->started,
			glass);
	}, overlay->lifetime());
	window->sizeValue() | rpl::on_next([=](QSize size) {
		overlay->setGeometry(QRect(QPoint(), size));
	}, overlay->lifetime());

	state->started = crl::now();
	state->animation.init([=](crl::time now) {
		const auto passed = now - state->started;
		if (!state->changed && passed > kIn + 60) {
			state->changed = true;
			SetDesign(design);
			overlay->raise();
		}
		if (state->changed && !state->leaving && passed > kHold) {
			state->leaving = now;
		}
		overlay->update();
		if (state->leaving && now - state->leaving > kOut) {
			crl::on_main(overlay, [=] { delete overlay; });
			return false;
		}
		return true;
	});
	overlay->show();
	overlay->raise();
	state->animation.start();
}

} // namespace Nano::Glass

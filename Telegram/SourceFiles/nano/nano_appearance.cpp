/*
This file is part of nanoGram,
an unofficial fork of Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "nano/nano_appearance.h"

#include "ui/nano_cupertino.h"

#include "nano/nano_plugins.h"

#include "core/application.h"
#include "core/core_settings.h"
#include "main/main_session.h"
#include "main/main_session_settings.h"
#include "storage/localstorage.h"
#include "ui/effects/animation_value.h"
#include "ui/painter.h"
#include "window/themes/window_theme.h"
#include "window/themes/window_themes_embedded.h"
#include "settings.h"

#include "data/data_wall_paper.h"
#include "mainwindow.h"
#include "ui/effects/animations.h"
#include "ui/rp_widget.h"
#include "ui/ui_utility.h"
#include "window/window_controller.h"
#include "styles/style_basic.h"
#include "styles/style_chat.h"
#include "styles/style_info.h"
#include "styles/style_window.h"

#include <array>

#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QSaveFile>

namespace Nano {
namespace {

[[nodiscard]] QString StoragePath() {
	return cWorkingDir() + u"tdata/nanogram_userpic_shape"_q;
}

[[nodiscard]] UserpicShape &Shape() {
	static auto result = [] {
		auto file = QFile(StoragePath());
		if (file.open(QIODevice::ReadOnly)) {
			const auto value = file.readAll().trimmed().toInt();
			if (value > 0 && value < kUserpicShapesCount) {
				return UserpicShape(value);
			}
		}
		return UserpicShape::Circle;
	}();
	return result;
}

[[nodiscard]] Window::Theme::EmbeddedType CurrentType() {
	return Window::Theme::IsNightMode()
		? Window::Theme::EmbeddedType::Night
		: Window::Theme::EmbeddedType::Default;
}

} // namespace

UserpicShape CurrentUserpicShape() {
	return (CurrentDesign() != Design::Material)
		? UserpicShape::Circle
		: Shape();
}

void SetUserpicShape(UserpicShape shape) {
	if (Shape() == shape) {
		return;
	}
	Shape() = shape;
	auto file = QSaveFile(StoragePath());
	if (file.open(QIODevice::WriteOnly)) {
		file.write(QByteArray::number(int(shape)));
		if (!file.commit()) {
			LOG(("nanoGram Error: could not save the userpic shape."));
		}
	}
	// userpic caches are checked against the palette version
	style::NotifyPaletteChanged();
}

QPainterPath UserpicShapePath(QRectF rect, UserpicShape shape) {
	auto result = QPainterPath();
	const auto size = rect.width();
	switch (shape) {
	case UserpicShape::Circle:
		result.addEllipse(rect);
		break;
	case UserpicShape::Squircle:
		result.addRoundedRect(rect, size * 0.3, size * 0.3);
		break;
	case UserpicShape::Flower: {
		// the same wavy shape as in the nanoGram logo
		constexpr auto kPoints = 120;
		constexpr auto kPetals = 7;
		const auto center = rect.center();
		const auto radius = size / 2. / 1.08;
		for (auto i = 0; i != kPoints; ++i) {
			const auto angle = 2 * M_PI * i / kPoints;
			const auto r = radius * (1 + 0.08 * std::cos(kPetals * angle));
			const auto point = QPointF(
				center.x() + r * std::sin(angle),
				center.y() - r * std::cos(angle));
			if (i) {
				result.lineTo(point);
			} else {
				result.moveTo(point);
			}
		}
		result.closeSubpath();
	} break;
	case UserpicShape::Drop: {
		const auto r = size / 2.;
		const auto small = size * 0.18;
		const auto left = rect.left();
		const auto top = rect.top();
		result.moveTo(left + r, top);
		result.lineTo(left + size - small, top);
		result.quadTo(left + size, top, left + size, top + small);
		result.lineTo(left + size, top + r);
		result.arcTo(QRectF(left, top, size, size), 0., -270.);
		result.closeSubpath();
	} break;
	}
	return result;
}

QPainterPath UserpicShapePath(QRectF rect) {
	return UserpicShapePath(rect, CurrentUserpicShape());
}

QImage ApplyUserpicShape(QImage image) {
	auto result = QImage(image.size(), QImage::Format_ARGB32_Premultiplied);
	result.setDevicePixelRatio(image.devicePixelRatio());
	result.fill(Qt::transparent);
	{
		auto p = QPainter(&result);
		auto hq = PainterHighQualityEnabler(p);
		p.setPen(Qt::NoPen);
		p.setBrush(QBrush(image));
		p.drawPath(UserpicShapePath(QRectF(QPointF(), QSizeF(image.size()))));
	}
	return result;
}

std::vector<QColor> MaterialAccents() {
	return {
		QColor(0x76, 0x57, 0xd6), // violet
		QColor(0x3d, 0x7b, 0xe0), // blue
		QColor(0x0f, 0x9d, 0x9a), // teal
		QColor(0x3c, 0x9f, 0x5b), // green
		QColor(0xd1, 0x47, 0x7e), // pink
		QColor(0xe0, 0x7b, 0x2c), // orange
		QColor(0xd6, 0x45, 0x45), // red
		QColor(0x6b, 0x6a, 0x75), // graphite
	};
}

namespace {

[[nodiscard]] QString ValuesPath() {
	return cWorkingDir() + u"tdata/nanogram_values"_q;
}

[[nodiscard]] base::flat_map<QByteArray, int> &Values() {
	static auto result = [] {
		auto values = base::flat_map<QByteArray, int>();
		auto file = QFile(ValuesPath());
		if (file.open(QIODevice::ReadOnly)) {
			for (const auto &line : file.readAll().split('\n')) {
				const auto parts = line.trimmed().split('=');
				if (parts.size() == 2) {
					values[parts[0]] = parts[1].toInt();
				}
			}
		}
		return values;
	}();
	return result;
}

[[nodiscard]] int Value(const char *key, int fallback) {
	const auto i = Values().find(QByteArray(key));
	return (i != end(Values())) ? i->second : fallback;
}

void SetValue(const char *key, int value) {
	Values()[QByteArray(key)] = value;
	auto data = QByteArray();
	for (const auto &[name, number] : Values()) {
		data += name + '=' + QByteArray::number(number) + '\n';
	}
	auto file = QSaveFile(ValuesPath());
	if (file.open(QIODevice::WriteOnly)) {
		file.write(data);
		if (!file.commit()) {
			LOG(("nanoGram Error: could not save values."));
		}
	}
}

} // namespace

namespace {

void ReapplyEmbeddedTheme() {
	using namespace Window::Theme;
	const auto type = CurrentType();
	for (const auto &scheme : EmbeddedThemes()) {
		if (scheme.type == type) {
			ApplyDefaultWithPath(scheme.path);
			KeepApplied();
			break;
		}
	}
}

[[nodiscard]] rpl::event_stream<bool> &GlassStream() {
	static auto result = rpl::event_stream<bool>();
	return result;
}

} // namespace

namespace {

// Discord-like sizes. Everything is laid out from these values, they are
// put back when another design is chosen.
void ApplyCordMetrics(bool enabled) {
	struct Saved {
		int photo = 0;
		int photoSkip = 0;
		int attached = 0;
		int servers = 0;
		int topBar = 0;
		style::UserpicButton info;
		style::margins margin;
		style::margins padding;
	};
	static auto saved = std::optional<Saved>();
	const auto set = [](const auto &reference, auto value) {
		const_cast<std::decay_t<decltype(reference)>&>(reference) = value;
	};
	const auto topBar = [&](int height) {
		// all the buttons stay in the middle of the chat header
		const auto delta = (height - st::topBarHeight) / 2;
		for (const auto button : {
			&st::topBarSearch,
			&st::topBarCloseChoose,
			&st::topBarMenuToggle,
			&st::topBarCall,
			&st::topBarGroupCall,
			&st::topBarInfo,
		}) {
			set(button->height, height);
			set(
				button->rippleAreaPosition,
				button->rippleAreaPosition + QPoint(0, delta));
			if (button->iconPosition.y() >= 0) {
				set(
					button->iconPosition,
					button->iconPosition + QPoint(0, delta));
			}
		}
		set(st::topBarHeight, height);
	};
	if (enabled && !saved) {
		saved = Saved{
			.photo = st::msgPhotoSize,
			.photoSkip = st::msgPhotoSkip,
			.attached = st::msgMarginTopAttached,
			.servers = st::windowFiltersWidth,
			.topBar = st::topBarHeight,
			.info = st::topBarInfoButton,
			.margin = st::msgMargin,
			.padding = st::msgPadding,
		};
		const auto px = [](int value) { return style::ConvertScale(value); };
		set(st::msgPhotoSize, px(40));
		set(st::msgPhotoSkip, px(56));
		set(st::msgMarginTopAttached, px(1));
		set(st::windowFiltersWidth, px(72));
		topBar(px(48));
		set(st::topBarInfoButton.size, QSize(px(40), px(48)));
		set(st::topBarInfoButton.photoSize, px(24));
		set(st::topBarInfoButton.photoPosition, QPoint(px(10), -1));
		set(st::msgMargin, style::margins(px(16), px(15), px(72), px(1)));
		set(st::msgPadding, style::margins(0, px(1), px(8), px(2)));
	} else if (!enabled && saved) {
		set(st::msgPhotoSize, saved->photo);
		set(st::msgPhotoSkip, saved->photoSkip);
		set(st::msgMarginTopAttached, saved->attached);
		set(st::windowFiltersWidth, saved->servers);
		topBar(saved->topBar);
		set(st::topBarInfoButton.size, saved->info.size);
		set(st::topBarInfoButton.photoSize, saved->info.photoSize);
		set(st::topBarInfoButton.photoPosition, saved->info.photoPosition);
		set(st::msgMargin, saved->margin);
		set(st::msgPadding, saved->padding);
		saved = std::nullopt;
	}
}

} // namespace

Design CurrentDesign() {
	static const auto &values = Values();
	const auto i = values.find(QByteArray("glass"));
	return (i == end(values) || i->second < 0 || i->second > 2)
		? Design::Material
		: Design(i->second);
}

bool GlassMode() {
	return CurrentDesign() == Design::Glass;
}

bool CordMode() {
	return CurrentDesign() == Design::Cord;
}

CordTheme CurrentCordTheme() {
	if (!Window::Theme::IsNightMode()) {
		return CordTheme::Light;
	}
	const auto value = Value("cord_theme", int(CordTheme::Dark));
	return (value >= 0 && value < int(CordTheme::Light))
		? CordTheme(value)
		: CordTheme::Dark;
}

CordColors CordPalette(CordTheme theme) {
	const auto c = [](uint32 rgb) { return QColor::fromRgb(rgb); };
	const auto accent = c(0x5865f2);
	switch (theme) {
	case CordTheme::Light: return {
		c(0xf3f3f4), c(0xfbfbfb), c(0xffffff), c(0xffffff), c(0xebeced),
		c(0x2e2e34), c(0x28282d), c(0x595a63), c(0x6c6d76),
		c(0x006dd4), c(0x269153), c(0xd6363f), accent };
	case CordTheme::Ash: return {
		c(0x2c2d32), c(0x323339), c(0x393a41), c(0x3f4048), c(0x43444c),
		c(0xf3f3f4), c(0xffffff), c(0xc5c6ca), c(0xabacb2),
		c(0x76aff6), c(0x3d9e60), c(0xda3e44), accent };
	case CordTheme::Dark: return {
		c(0x121214), c(0x1a1a1e), c(0x222327), c(0x2c2d32), c(0x2a2a2f),
		c(0xefeff1), c(0xfbfbfb), c(0xabacb2), c(0x96979e),
		c(0x4d96ee), c(0x3d9e60), c(0xda3e44), accent };
	case CordTheme::Onyx: return {
		c(0x000000), c(0x000000), c(0x101013), c(0x17181b), c(0x17181c),
		c(0xd4d5d8), c(0xdcdcdf), c(0x96979e), c(0x81828a),
		c(0x2781e7), c(0x3d9e60), c(0xda3e44), accent };
	}
	Unexpected("Theme in CordPalette.");
}

CordColors CordPalette() {
	return CordPalette(CurrentCordTheme());
}

rpl::producer<bool> GlassModeChanges() {
	return GlassStream().events();
}

namespace {

void ReapplyPalette() {
	const auto path = Window::Theme::Background()->themeObject().pathAbsolute;
	if (path.isEmpty() || Window::Theme::IsEmbeddedTheme(path)) {
		ReapplyEmbeddedTheme(); // the palette of the new design
	} else {
		style::NotifyPaletteChanged();
	}
}

} // namespace

void SetDesign(Design design) {
	if (CurrentDesign() == design) {
		return;
	}
	SetValue("glass", int(design));
	Ui::Cupertino::SetEnabled(GlassMode());
	Ui::Cupertino::SetPlainSurfaces(CordMode());
	ApplyCordMetrics(CordMode());
	ReapplyPalette();
	ApplyAccentWallpaper();
	GlassStream().fire(GlassMode());
}

void SetCordTheme(CordTheme theme) {
	if (theme != CordTheme::Light) {
		SetValue("cord_theme", int(theme));
	}
	if (Window::Theme::IsNightMode() != (theme != CordTheme::Light)) {
		Window::Theme::ToggleNightMode();
		Window::Theme::KeepApplied();
	} else {
		ReapplyPalette();
	}
}

QColor CurrentAccent() {
	using namespace Window::Theme;
	const auto type = CurrentType();
	if (const auto color = Core::App().settings().themesAccentColors().get(type)) {
		return *color;
	}
	for (const auto &scheme : EmbeddedThemes()) {
		if (scheme.type == type) {
			return scheme.accentColor;
		}
	}
	return MaterialAccents().front();
}

void SetAccent(const QColor &color) {
	using namespace Window::Theme;
	const auto type = CurrentType();
	auto &colors = Core::App().settings().themesAccentColors();
	if (GlassMode()) {
		// until then the glass keeps the green wallpaper of macOS
		SetValue("glass_accent_wallpaper", 1);
	}
	if (colors.get(type) == color) {
		ApplyAccentWallpaper();
		return;
	}
	colors.set(type, color);
	Local::writeSettings();
	ReapplyEmbeddedTheme();
	ApplyAccentWallpaper();
}

void ToggleDarkTheme(not_null<Window::Controller*> window) {
	Window::Theme::ToggleNightModeWithConfirmation(window, [] {
		Window::Theme::ToggleNightMode();
	});
}


bool CookieGroups() {
	return (CurrentDesign() == Design::Material)
		&& (Value("cookie_groups", 1) != 0);
}

void SetCookieGroups(bool enabled) {
	SetValue("cookie_groups", enabled ? 1 : 0);
	style::NotifyPaletteChanged();
}

QImage ApplyCookieShape(QImage image) {
	auto result = QImage(image.size(), QImage::Format_ARGB32_Premultiplied);
	result.setDevicePixelRatio(image.devicePixelRatio());
	result.fill(Qt::transparent);
	auto path = QPainterPath();
	{
		// Material 3 Expressive "cookie 9" shape
		constexpr auto kPoints = 180;
		constexpr auto kBumps = 9;
		const auto size = double(image.width());
		const auto center = QPointF(size / 2., size / 2.);
		const auto radius = size / 2. / 1.06;
		for (auto i = 0; i != kPoints; ++i) {
			const auto angle = 2 * M_PI * i / kPoints;
			const auto r = radius * (1 + 0.06 * std::cos(kBumps * angle));
			const auto point = QPointF(
				center.x() + r * std::sin(angle),
				center.y() - r * std::cos(angle));
			if (i) {
				path.lineTo(point);
			} else {
				path.moveTo(point);
			}
		}
		path.closeSubpath();
	}
	{
		auto p = QPainter(&result);
		auto hq = PainterHighQualityEnabler(p);
		p.setPen(Qt::NoPen);
		p.setBrush(QBrush(image));
		p.drawPath(path);
	}
	return result;
}

bool DynamicColor() {
	return Value("dynamic_color", 0) != 0;
}

void SetDynamicColor(bool enabled) {
	SetValue("dynamic_color", enabled ? 1 : 0);
	if (enabled) {
		ApplyDynamicColor();
	}
}

namespace {

// The dominant saturated hue of the wallpaper, turned into an accent.
[[nodiscard]] std::optional<QColor> WallpaperAccent(QImage image) {
	if (image.isNull()) {
		return std::nullopt;
	}
	image = image.scaled(48, 48, Qt::IgnoreAspectRatio, Qt::SmoothTransformation)
		.convertToFormat(QImage::Format_ARGB32);
	constexpr auto kBins = 36;
	auto weight = std::array<double, kBins>{};
	auto saturation = std::array<double, kBins>{};
	for (auto y = 0; y != image.height(); ++y) {
		for (auto x = 0; x != image.width(); ++x) {
			const auto c = QColor::fromRgb(image.pixel(x, y));
			const auto h = c.hsvHue();
			const auto s = c.hsvSaturation();
			const auto v = c.value();
			if (h < 0 || s < 40 || v < 40) {
				continue;
			}
			const auto bin = (h * kBins) / 360;
			const auto w = (s / 255.) * (v / 255.);
			weight[bin] += w;
			saturation[bin] += s * w;
		}
	}
	const auto best = std::max_element(weight.begin(), weight.end());
	if (*best < 4.) {
		return std::nullopt; // a gray wallpaper keeps the accent
	}
	const auto bin = int(best - weight.begin());
	const auto hue = (bin * 360 + 180) / kBins;
	const auto sat = std::clamp(int(saturation[bin] / *best), 110, 200);
	return QColor::fromHsl(hue, sat, 120);
}

} // namespace

void ApplyDynamicColor() {
	if (!DynamicColor() || CordMode()) {
		return;
	}
	using namespace Window::Theme;
	const auto background = Background();
	auto image = background->prepared();
	if (image.isNull()) {
		image = background->gradientForFill();
	}
	if (const auto accent = WallpaperAccent(std::move(image))) {
		SetAccent(*accent);
	}
}

std::vector<int> BubbleRadii() {
	return { 0, 6, 12, 20 };
}

int BubbleRadius() {
	const auto value = Value("bubble_radius", 0);
	const auto radii = BubbleRadii();
	return (ranges::find(radii, value) != end(radii)) ? value : 0;
}

void SetBubbleRadius(int radius) {
	SetValue("bubble_radius", radius);
}

bool BubbleTails() {
	return !CordMode() && (Value("bubble_tails", 1) != 0);
}

void SetBubbleTails(bool enabled) {
	SetValue("bubble_tails", enabled ? 1 : 0);
}

bool BubbleShadow() {
	return Value("bubble_shadow", 1) != 0;
}

void SetBubbleShadow(bool enabled) {
	SetValue("bubble_shadow", enabled ? 1 : 0);
	style::NotifyPaletteChanged();
}

namespace {

[[nodiscard]] QString OwnRingtonePath() {
	return cWorkingDir() + u"tdata/nanogram_ringtone"_q;
}

[[nodiscard]] QString OwnRingtoneNamePath() {
	return cWorkingDir() + u"tdata/nanogram_ringtone_name"_q;
}

[[nodiscard]] bool WriteFile(const QString &path, const QByteArray &data) {
	auto file = QSaveFile(path);
	return file.open(QIODevice::WriteOnly)
		&& (file.write(data) == data.size())
		&& file.commit();
}

} // namespace

Ringtone CurrentRingtone() {
	const auto value = Value("ringtone", 0);
	return (value == int(Ringtone::Nano))
		? Ringtone::Nano
		: (value == int(Ringtone::Own) && QFile::exists(OwnRingtonePath()))
		? Ringtone::Own
		: Ringtone::Default;
}

void SetRingtone(Ringtone value) {
	SetValue("ringtone", int(value));
}

QString RingtonePath() {
	switch (CurrentRingtone()) {
	case Ringtone::Nano: return u":/sounds/nano_ringtone.opus"_q;
	case Ringtone::Own: return OwnRingtonePath();
	case Ringtone::Default: break;
	}
	return QString();
}

QString OwnRingtoneName() {
	if (!QFile::exists(OwnRingtonePath())) {
		return QString();
	}
	auto file = QFile(OwnRingtoneNamePath());
	const auto name = file.open(QIODevice::ReadOnly)
		? QString::fromUtf8(file.readAll()).trimmed()
		: QString();
	return name.isEmpty() ? u"mp3"_q : name;
}

bool SetOwnRingtone(const QString &path) {
	auto file = QFile(path);
	if (!file.open(QIODevice::ReadOnly)
		|| !WriteFile(OwnRingtonePath(), file.readAll())) {
		return false;
	}
	[[maybe_unused]] const auto named = WriteFile(
		OwnRingtoneNamePath(),
		QFileInfo(path).fileName().toUtf8());
	SetRingtone(Ringtone::Own);
	return true;
}

bool StreamerMode() {
	return Value("streamer", 0) != 0;
}

void SetStreamerMode(bool enabled, not_null<Main::Session*> session) {
	if (StreamerMode() == enabled) {
		return;
	}
	auto &settings = session->settings();
	if (enabled) {
		// remember the choice of the user to bring it back later
		SetValue("streamer_phone_was_hidden", settings.phoneNumberHidden() ? 1 : 0);
		settings.setPhoneNumberHidden(true);
	} else {
		settings.setPhoneNumberHidden(
			Value("streamer_phone_was_hidden", 0) != 0);
	}
	session->saveSettingsDelayed();
	SetValue("streamer", enabled ? 1 : 0);
	style::NotifyPaletteChanged();
}

ChatStyle CurrentChatStyle() {
	return (CordMode() || Value("chat_style", 1) == 0)
		? ChatStyle::Phone : ChatStyle::Concept;
}

void SetChatStyle(ChatStyle style) {
	SetValue("chat_style", int(style));
	if (style == ChatStyle::Concept) {
		SetBubbleRadius(20);
		SetBubbleTails(false);
		SetBubbleShadow(false);
	} else {
		SetBubbleRadius(0);
		SetBubbleTails(true);
		SetBubbleShadow(true);
	}
}

bool NavigationRail() {
	return Value("navigation_rail", 1) != 0;
}

void SetNavigationRail(bool enabled) {
	SetValue("navigation_rail", enabled ? 1 : 0);
}

std::vector<QColor> WallpaperColors() {
	const auto accent = CurrentAccent();
	const auto hue = std::max(accent.hslHue(), 0);
	const auto saturation = std::min(accent.hslSaturation(), 170);
	const auto make = [&](int lightness, int hueShift) {
		return QColor::fromHsl((hue + hueShift + 360) % 360, saturation, lightness);
	};
	return { make(226, -8), make(176, 6), make(214, 12), make(194, -4) };
}

void RefreshDefaultWallpaper() {
	using namespace Window::Theme;
	if (Data::IsDefaultWallPaper(Background()->paper())) {
		Background()->set(Data::DefaultWallPaper());
	}
}

bool AccentWallpapers() {
	return Value("accent_wallpapers", 1) != 0;
}

void SetAccentWallpapers(bool enabled) {
	SetValue("accent_wallpapers", enabled ? 1 : 0);
	if (enabled) {
		ApplyAccentWallpaper();
	}
}

QImage DesignWallpaper(bool glass, bool dark) {
	static const auto names = std::array<const char*, 8>{
		"violet", "blue", "teal", "green", "pink", "orange", "red", "graphite",
	};
	const auto accents = MaterialAccents();
	const auto i = ranges::find(accents, CurrentAccent());
	auto index = (i != end(accents)) ? int(i - begin(accents)) : 0;
	if (glass && !Value("glass_accent_wallpaper", 0)) {
		index = 3;
	}
	return QImage((glass
		? u":/gui/art/nano/glass/"_q
		: u":/gui/art/nano/wallpapers/"_q)
		+ QString::fromLatin1(names[index])
		+ (dark ? u"-dark"_q : u"-light"_q)
		+ (glass ? u".jpg"_q : u".png"_q));
}

void ApplyAccentWallpaper() {
	// with Material You the wallpaper drives the accent, not the other way
	if (CordMode() || !AccentWallpapers() || DynamicColor()) {
		return;
	}
	auto image = DesignWallpaper(GlassMode(), Window::Theme::IsNightMode());
	if (image.isNull()) {
		LOG(("nanoGram Error: no wallpaper."));
		return;
	}
	using namespace Window::Theme;
	Background()->set(Data::CustomWallPaper(), std::move(image));
	Background()->setTile(false);
}

namespace {

// Material 3: the navigation rail sits on the same surface as the chat
// list, only the active indicator is tonal.
void ApplyMaterialRail() {
	const auto surface = st::dialogsBg->c;
	const auto indicator = st::sideBarBgActive->c;
	const auto set = [](const char *name, QColor color) {
		style::main_palette::setColor(
			QLatin1String(name),
			uchar(color.red()),
			uchar(color.green()),
			uchar(color.blue()),
			uchar(255));
	};
	set("sideBarBg", surface);
	{
		// the filled message field: a step above the compose area
		const auto area = st::historyComposeAreaBg->c;
		const auto fg = st::historyComposeAreaFg->c;
		const auto dark = area.lightness() < 128;
		const auto part = dark ? 0.17 : 0.09;   // visible on tinted and wallpaper themes too
		set("historyComposePillBg", QColor(
			int(area.red() + (fg.red() - area.red()) * part),
			int(area.green() + (fg.green() - area.green()) * part),
			int(area.blue() + (fg.blue() - area.blue()) * part)));
	}
	set("sideBarBgRipple", QColor(
		(surface.red() + indicator.red()) / 2,
		(surface.green() + indicator.green()) / 2,
		(surface.blue() + indicator.blue()) / 2));
}

} // namespace

namespace {

// Material You: every neutral color takes the hue of the accent and keeps
// its lightness, like the neutral tonal palettes of Material 3.
void ApplyMaterialTones() {
	const auto hue = CurrentAccent().hslHueF();
	if (hue < 0. || CurrentAccent().hslSaturationF() < 0.08) {
		return; // graphite stays neutral
	}
	static constexpr const char *kNames[] = {
#include "nano/nano_palette_names.inc"
	};
	const auto palette = style::main_palette::get();
	for (const auto name : kNames) {
		const auto key = QLatin1String(name);
		const auto index = style::internal::GetPaletteIndex(key);
		if (index < 0) {
			continue;
		}
		const auto was = palette->colorAtIndex(index)->c;
		const auto high = std::max({ was.red(), was.green(), was.blue() });
		const auto low = std::min({ was.red(), was.green(), was.blue() });
		const auto background = key.contains(QLatin1String("Bg"))
			&& !key.contains(QLatin1String("Fg"));
		if (!was.alpha()
			|| (high - low) > 40
			|| (!background && (low > 250 || high < 5))) {
			continue; // accents, white text on accents and pure black
		}
		const auto l = was.lightnessF();
		// white surfaces go down to the tone 98
		const auto lightness = (background && l > 0.985) ? 0.982 : l;
		const auto saturation = (l > 0.9)
			? 0.62
			: (l > 0.6)
			? 0.18
			: background
			? 0.17
			: 0.11;
		const auto now = QColor::fromHslF(hue, saturation, lightness);
		style::main_palette::setColor(
			key,
			uchar(now.red()),
			uchar(now.green()),
			uchar(now.blue()),
			uchar(was.alpha()));
	}
}

// The calm surfaces of the macOS app, the glass adds the rest.
void ApplyGlassTones() {
	const auto set = [](const char *name, QColor color) {
		style::main_palette::setColor(
			QLatin1String(name),
			uchar(color.red()),
			uchar(color.green()),
			uchar(color.blue()),
			uchar(color.alpha()));
	};
	const auto dark = st::windowBg->c.lightness() < 128;

	// neutral grays with a drop of cold blue, no tint of the accent
	static constexpr const char *kNames[] = {
#include "nano/nano_palette_names.inc"
	};
	const auto palette = style::main_palette::get();
	const auto accent = st::windowBgActive->c;
	for (const auto name : kNames) {
		const auto key = QLatin1String(name);
		const auto index = style::internal::GetPaletteIndex(key);
		if (index < 0) {
			continue;
		}
		const auto was = palette->colorAtIndex(index)->c;
		const auto high = std::max({ was.red(), was.green(), was.blue() });
		const auto low = std::min({ was.red(), was.green(), was.blue() });
		if (!was.alpha() || (high - low) > 46 || low > 250 || high < 5) {
			continue;
		}
		const auto background = key.contains(QLatin1String("Bg"))
			&& !key.contains(QLatin1String("Fg"));
		const auto l = was.lightnessF();
		const auto saturation = !background
			? 0.03
			: (l > 0.9)
			? 0.14
			: (l < 0.35)
			? 0.18
			: 0.04;
		auto now = QColor::fromHslF(0.585, saturation, l);
		now.setAlpha(was.alpha());
		set(name, now);
	}
	const auto alpha = [](QColor color, int value) {
		color.setAlpha(value);
		return color;
	};
	const auto card = dark ? QColor(0x1c, 0x24, 0x2d) : QColor(0xf7, 0xf9, 0xfb);
	const auto field = dark ? QColor(0x14, 0x1b, 0x22) : QColor(0xff, 0xff, 0xff);
	const auto gray = dark ? QColor(0x8f, 0x9a, 0xa6) : QColor(0x8e, 0x8e, 0x93);
	const auto white = QColor(255, 255, 255);
	set("dialogsBg", card);
	set("filterInputInactiveBg", field);
	set("filterInputActiveBg", field);
	set("windowSubTextFg", gray);
	set("windowSubTextFgOver", gray);
	set("dialogsDateFg", gray);
	set("dialogsTextFg", gray);
	set("dialogsBgOver", dark ? QColor(0x25, 0x2f, 0x3a) : QColor(0xea, 0xed, 0xf1));
	set("dialogsRippleBg", dark ? QColor(0x2c, 0x37, 0x43) : QColor(0xdf, 0xe3, 0xe8));
	set("dialogsUnreadBg", accent);
	set("dialogsUnreadFg", white);
	set("dialogsUnreadBgMuted", dark ? QColor(0x5a, 0x66, 0x73) : QColor(0xb1, 0xb1, 0xb7));

	// the open chat: white on the solid accent
	set("dialogsBgActive", accent);
	set("dialogsRippleBgActive", accent.darker(112));
	for (const auto name : {
		"dialogsNameFgActive",
		"dialogsChatIconFgActive",
		"dialogsTextFgServiceActive",
		"dialogsDraftFgActive",
		"dialogsVerifiedIconBgActive",
		"dialogsSendingIconFgActive",
		"dialogsSentIconFgActive",
		"dialogsUnreadBgActive",
		"dialogsOnlineBadgeFgActive",
		"dialogsScamFgActive",
	}) {
		set(name, white);
	}
	set("dialogsDateFgActive", alpha(white, 215));
	set("dialogsTextFgActive", alpha(white, 215));
	set("dialogsUnreadBgMutedActive", alpha(white, 190));
	set("dialogsUnreadFgActive", accent);
	set("dialogsVerifiedIconFgActive", accent);

	// everything below lies on the glass, it has no background of its own
	for (const auto name : {
		"historyComposePillBg",
		"historyComposeAreaBg",
		"historyComposeButtonBg",
		"historyComposeButtonBgOver",
	}) {
		set(name, alpha(card, 0));
	}
	set("historyComposeButtonBgRipple", alpha(dark ? white : QColor(0, 0, 0), 20));
	set("historyComposeIconFg", dark ? QColor(0xd8, 0xde, 0xe4) : QColor(0x3a, 0x3a, 0x3c));
	set("historyComposeIconFgOver", dark ? white : QColor(0, 0, 0));
	set("layerBg", QColor(0, 0, 0, dark ? 110 : 56));
	set("historyUnreadBarBg", dark ? QColor(20, 24, 30, 130) : QColor(255, 255, 255, 120));
	set("historyUnreadBarBorder", QColor(0, 0, 0, 0));
	set("historyUnreadBarFg", dark ? white : QColor(0x3a, 0x3a, 0x3c));
	set("msgInBg", dark ? QColor(0x21, 0x2a, 0x34) : white);
	set("msgInBgSelected", dark ? QColor(0x2d, 0x3b, 0x4a) : QColor(0xdc, 0xe9, 0xf7));
}

} // namespace

namespace {

[[nodiscard]] QColor CordMix(QColor base, QColor over, float64 part) {
	return QColor(
		int(base.red() + (over.red() - base.red()) * part),
		int(base.green() + (over.green() - base.green()) * part),
		int(base.blue() + (over.blue() - base.blue()) * part));
}

void ApplyCordTones() {
	// the night mode flag changes only when the switch is confirmed, so the
	// freshly loaded palette tells which one is being applied
	const auto night = (st::windowBg->c.lightness() < 128);
	const auto value = Value("cord_theme", int(CordTheme::Dark));
	const auto c = CordPalette(!night
		? CordTheme::Light
		: (value >= 0 && value < int(CordTheme::Light))
		? CordTheme(value)
		: CordTheme::Dark);
	const auto set = [](const char *name, QColor color) {
		style::main_palette::setColor(
			QLatin1String(name),
			uchar(color.red()),
			uchar(color.green()),
			uchar(color.blue()),
			uchar(color.alpha()));
	};
	const auto all = [&](
			std::initializer_list<const char*> names,
			QColor color) {
		for (const auto name : names) {
			set(name, color);
		}
	};
	const auto alpha = [](QColor color, int value) {
		color.setAlpha(value);
		return color;
	};
	const auto over = QColor(0x97, 0x97, 0x9f);
	const auto mix = [&](QColor base, float64 part) {
		return CordMix(base, over, part);
	};
	const auto dark = c.chat.lightness() < 128;
	const auto white = QColor(255, 255, 255);

	// everything without a rule below: calm grays around the chat surface,
	// the accent of the theme turns to the blue-violet one
	static constexpr const char *kNames[] = {
#include "nano/nano_palette_names.inc"
	};
	const auto palette = style::main_palette::get();
	const auto wasBase = st::windowBg->c.lightnessF();
	const auto wasHue = st::windowBgActive->c.hslHueF();
	for (const auto name : kNames) {
		const auto key = QLatin1String(name);
		const auto index = style::internal::GetPaletteIndex(key);
		if (index < 0) {
			continue;
		}
		const auto was = palette->colorAtIndex(index)->c;
		if (!was.alpha()) {
			continue;
		}
		const auto high = std::max({ was.red(), was.green(), was.blue() });
		const auto low = std::min({ was.red(), was.green(), was.blue() });
		const auto l = was.lightnessF();
		auto now = was;
		if (high - low > 46) {
			const auto away = std::abs(double(was.hslHueF()) - wasHue);
			if (wasHue < 0. || std::min(away, 1. - away) > 0.09) {
				continue; // red, green and so on
			}
			now = QColor::fromHslF(
				c.accent.hslHueF(),
				c.accent.hslSaturationF(),
				l);
		} else {
			const auto background = key.contains(QLatin1String("Bg"))
				&& !key.contains(QLatin1String("Fg"));
			const auto shift = background
				? (c.chat.lightnessF() - wasBase)
				: 0.;
			now = QColor::fromHslF(
				0.66,
				0.05,
				std::clamp(l + shift, 0., 1.));
		}
		now.setAlpha(was.alpha());
		set(name, now);
	}

	all({ "windowBg", "topBarBg", "historyComposeAreaBg", "historyPinnedBg",
		"historyComposeButtonBg", "contactsBg", "introBg", "boxBg",
		"filterInputActiveBg", "notificationBg", "lightButtonBg",
	}, c.chat);
	all({ "windowBgOver", "contactsBgOver", "historyComposeButtonBgOver",
		"lightButtonBgOver",
	}, mix(c.chat, .12));
	all({ "windowBgRipple", "historyComposeButtonBgRipple",
		"lightButtonBgRipple",
	}, mix(c.chat, .2));
	all({ "windowFg", "windowFgOver", "historyTextInFg", "historyTextOutFg",
		"historyTextInFgSelected", "historyTextOutFgSelected",
		"historyComposeAreaFg", "boxTextFg", "contactsNameFg",
	}, c.text);
	all({ "windowBoldFg", "windowBoldFgOver", "boxTitleFg",
		"historyFileNameInFg", "historyFileNameInFgSelected",
		"introTitleFg",
	}, c.strong);
	all({ "windowSubTextFg", "windowSubTextFgOver", "contactsStatusFg",
		"contactsStatusFgOver", "placeholderFg", "placeholderFgActive", "boxTitleAdditionalFg",
		"msgInDateFg", "msgInDateFgSelected", "mediaInFg",
		"mediaInFgSelected", "historyComposeAreaFgService",
	}, c.muted);
	all({ "windowBgActive", "activeButtonBg", "activeLineFg",
		"historySendIconFg", "historySendIconFgOver", "sliderBgActive",
		"dialogsVerifiedIconBg", "dialogsVerifiedIconBgOver",
		"dialogsVerifiedIconBgActive", "filterInputBorderFg",
	}, c.accent);
	all({ "activeButtonBgOver" }, c.accent.darker(114));
	all({ "activeButtonBgRipple" }, c.accent.darker(130));
	all({ "windowActiveTextFg", "historyLinkInFg", "historyLinkInFgSelected",
		"historyLinkOutFg", "historyLinkOutFgSelected", "msgInServiceFg",
		"msgInServiceFgSelected", "lightButtonFg", "lightButtonFgOver",
		"contactsStatusFgOnline", "msgInReplyBarColor",
		"msgInReplyBarSelColor", "historyReplyIconFg",
	}, c.link);
	all({ "menuIconFg", "historyComposeIconFg", "dialogsMenuIconFg",
		"emojiIconFg", "cancelIconFg", "smallCloseIconFg",
	}, c.subtle);
	all({ "menuIconFgOver", "historyComposeIconFgOver", "cancelIconFgOver",
		"dialogsMenuIconFgOver", "smallCloseIconFgOver",
	}, c.strong);

	// menus and panels are a step above the chat
	all({ "menuBg", "emojiPanBg", "emojiPanHeaderBg", "historyToDownBg",
		"stickerPreviewBg",
	}, c.highest);
	all({ "menuBgOver", "historyToDownBgOver" }, mix(c.highest, .14));
	all({ "menuBgRipple", "historyToDownBgRipple" }, mix(c.highest, .22));
	all({ "emojiPanCategories" }, mix(c.highest, .06));
	all({ "boxDividerBg", "boxSearchBg" }, dark ? c.lower : c.lowest);
	all({ "historyReplyBg", "searchedBarBg", "historyForwardChooseBg",
	}, c.lower);

	// channels
	all({ "dialogsBg", "mainMenuBg", "mainMenuCoverBg" }, c.lower);
	all({ "dialogsBgOver" }, mix(c.lower, .12));
	all({ "dialogsBgActive" }, mix(c.lower, .22));
	all({ "dialogsRippleBg" }, mix(c.lower, .2));
	all({ "dialogsRippleBgActive" }, mix(c.lower, .3));
	all({ "filterInputInactiveBg", "filterInputActiveBg" }, c.field);
	all({ "dialogsNameFg", "dialogsNameFgOver", "dialogsNameFgActive",
		"dialogsTextFgActive",
	}, c.strong);
	all({ "dialogsTextFg", "dialogsTextFgOver", "dialogsDateFg",
		"dialogsDateFgOver", "dialogsDateFgActive", "dialogsArchiveFg",
		"dialogsArchiveFgOver",
	}, c.muted);
	all({ "dialogsTextFgService", "dialogsTextFgServiceOver",
		"dialogsTextFgServiceActive", "dialogsChatIconFg",
		"dialogsChatIconFgOver", "dialogsChatIconFgActive",
		"dialogsSentIconFg", "dialogsSentIconFgOver",
		"dialogsSentIconFgActive", "dialogsSendingIconFg",
		"dialogsSendingIconFgOver", "dialogsSendingIconFgActive",
	}, c.subtle);
	all({ "dialogsDraftFg", "dialogsDraftFgOver", "dialogsDraftFgActive",
	}, c.danger);
	all({ "dialogsUnreadBg", "dialogsUnreadBgOver", "dialogsUnreadBgActive",
		"sideBarBadgeBg", "sideBarBadgeBgActive",
	}, c.danger);
	all({ "dialogsUnreadBgMuted", "dialogsUnreadBgMutedOver",
		"dialogsUnreadBgMutedActive", "sideBarBadgeBgMuted",
		"sideBarBadgeBgMutedActive",
	}, dark ? QColor(0x5a, 0x5b, 0x64) : QColor(0xa0, 0xa1, 0xaa));
	all({ "dialogsUnreadFg", "dialogsUnreadFgOver", "dialogsUnreadFgActive",
		"dialogsVerifiedIconFg", "dialogsVerifiedIconFgOver",
		"dialogsVerifiedIconFgActive", "sideBarBadgeFg", "activeButtonFg",
		"activeButtonFgOver", "windowFgActive",
	}, white);
	all({ "dialogsOnlineBadgeFg", "dialogsOnlineBadgeFgActive",
	}, c.online);

	// servers and the title above them
	all({ "sideBarBg", "titleBg", "titleBgActive", "titleButtonBg",
		"titleButtonBgActive", "titleButtonCloseBg",
		"titleButtonCloseBgActive",
	}, c.lowest);
	all({ "sideBarBgActive", "titleButtonBgOver", "titleButtonBgActiveOver",
	}, mix(c.lowest, .22));
	all({ "sideBarBgRipple" }, mix(c.lowest, .16));
	all({ "sideBarTextFg", "sideBarIconFg", "titleFg", "titleButtonFg",
		"titleButtonFgActive", "titleButtonCloseFg",
		"titleButtonCloseFgActive",
	}, c.muted);
	all({ "sideBarTextFgActive", "sideBarIconFgActive", "titleFgActive",
		"titleButtonFgOver", "titleButtonFgActiveOver",
	}, c.strong);

	// messages are plain rows, there is no bubble at all
	all({ "msgInBg", "msgInShadow", "msgInShadowSelected" }, alpha(c.chat, 0));
	all({ "msgInBgSelected" }, alpha(c.accent, 60));
	all({ "historyComposePillBg" }, c.field);
	all({ "historyOutIconFg", "historyOutIconFgSelected",
		"historySendingOutIconFg", "historySendingInIconFg",
	}, c.muted);
	all({ "msgFileInBg", "msgFileInBgSelected", "msgFileOutBg",
		"msgFileOutBgSelected", "msgWaveformInActive",
		"msgWaveformInActiveSelected", "msgWaveformOutActive",
		"msgWaveformOutActiveSelected",
	}, c.accent);
	all({ "msgFileInBgOver" }, c.accent.darker(114));
	all({ "mediaPlayerActiveFg", "mediaPlayerDisabledFg" }, c.accent);
	all({ "mediaPlayerInactiveFg", "sliderBgInactive" }, mix(c.chat, .4));
	all({ "historyFileInIconFg", "historyFileInIconFgSelected",
		"historyFileOutIconFg", "historyFileOutIconFgSelected",
		"historyFileInRadialFg", "historyFileInRadialFgSelected",
		"historyFileOutRadialFg", "historyFileOutRadialFgSelected",
		"historyFileThumbIconFg", "historyFileThumbIconFgSelected",
		"historyFileThumbRadialFg", "historyFileThumbRadialFgSelected",
	}, white);
	all({ "msgWaveformInInactive", "msgWaveformInInactiveSelected",
		"msgWaveformOutInactive", "msgWaveformOutInactiveSelected",
	}, mix(c.chat, .5));
	all({ "msgServiceBg" }, mix(c.chat, .14));
	all({ "msgServiceBgSelected" }, mix(c.chat, .3));
	all({ "msgServiceFg" }, c.subtle);
	all({ "shadowFg", "historyUnreadBarBorder" }, alpha(over, dark ? 31 : 71));
	all({ "titleShadow" }, alpha(over, 0));
}

} // namespace

void AdjustIncomingBubbles() {
	if (CordMode()) {
		ApplyCordTones();
		ApplyPluginColors();
		return;
	}
	if (!GlassMode()) {
		ApplyMaterialTones();
	}
	ApplyMaterialRail();
	if (GlassMode()) {
		ApplyGlassTones();
	}
	if (GlassMode() || CurrentChatStyle() != ChatStyle::Concept) {
		ApplyPluginColors();
		return;
	}
	const auto mix = [](QColor a, QColor b, float64 part) {
		return QColor(
			int(a.red() + (b.red() - a.red()) * part),
			int(a.green() + (b.green() - a.green()) * part),
			int(a.blue() + (b.blue() - a.blue()) * part));
	};
	const auto background = st::windowBg->c;
	const auto accent = st::windowBgActive->c;
	const auto dark = background.lightness() < 128;
	const auto set = [&](const char *name, float64 part) {
		const auto color = mix(background, accent, part);
		style::main_palette::setColor(
			QLatin1String(name),
			uchar(color.red()),
			uchar(color.green()),
			uchar(color.blue()),
			uchar(255));
	};
	// a secondary tone of the accent, own bubbles stay saturated
	set("msgInBg", dark ? 0.22 : 0.16);
	set("msgInBgSelected", dark ? 0.32 : 0.26);
	// the default tone is lost on such a bubble
	set("msgWaveformInInactive", dark ? 0.8 : 0.46);
	set("msgWaveformInInactiveSelected", dark ? 0.86 : 0.54);
	ApplyPluginColors();
}

void StartCordMetrics() {
	ApplyCordMetrics(CordMode());
}

void ToggleDarkThemeSmooth(not_null<Window::Controller*> window) {
	const auto widget = window->widget();
	auto snapshot = Ui::GrabWidget(widget);
	ToggleDarkTheme(window);

	const auto overlay = Ui::CreateChild<Ui::RpWidget>(widget.get());
	overlay->setAttribute(Qt::WA_TransparentForMouseEvents);
	overlay->setGeometry(widget->rect());
	struct State {
		QPixmap snapshot;
		Ui::Animations::Simple fade;
	};
	const auto state = overlay->lifetime().make_state<State>();
	state->snapshot = std::move(snapshot);
	overlay->paintRequest(
	) | rpl::on_next([=] {
		auto p = QPainter(overlay);
		p.setOpacity(state->fade.value(0.));
		p.drawPixmap(0, 0, state->snapshot);
	}, overlay->lifetime());
	overlay->show();
	overlay->raise();
	state->fade.start([=] {
		overlay->update();
		if (!state->fade.animating()) {
			crl::on_main(overlay, [=] { delete overlay; });
		}
	}, 1., 0., 450, anim::easeOutCubic);
}

void StartAppearance() {
	Ui::Cupertino::SetEnabled(GlassMode());
	Ui::Cupertino::SetPlainSurfaces(CordMode());
	if (GlassMode() || CordMode()) {
		// called before the styles are started, San Francisco is not free
		style::SetNanoFontFamily(u"Inter"_q);
	}
	static auto lifetime = rpl::lifetime();
	Window::Theme::IsNightModeValue(
	) | rpl::skip(1) | rpl::on_next([] {
		// the theme switch finishes later, then the palette is ready
		crl::on_main([] { ApplyAccentWallpaper(); });
	}, lifetime);
	Window::Theme::Background()->updates(
	) | rpl::filter([](const Window::Theme::BackgroundUpdate &update) {
		return update.type == Window::Theme::BackgroundUpdate::Type::New;
	}) | rpl::on_next([] {
		crl::on_main([] { ApplyDynamicColor(); });
	}, lifetime);
}

namespace {

[[nodiscard]] QString NotesPath() {
	return cWorkingDir() + u"tdata/nanogram_notes.json"_q;
}

[[nodiscard]] QJsonObject &Notes() {
	static auto result = [] {
		auto file = QFile(NotesPath());
		return file.open(QIODevice::ReadOnly)
			? QJsonDocument::fromJson(file.readAll()).object()
			: QJsonObject();
	}();
	return result;
}

} // namespace

QString Note(uint64 peerId) {
	return Notes().value(QString::number(peerId)).toString();
}

void SetNote(uint64 peerId, const QString &text) {
	const auto key = QString::number(peerId);
	if (text.trimmed().isEmpty()) {
		Notes().remove(key);
	} else {
		Notes()[key] = text.trimmed();
	}
	auto file = QSaveFile(NotesPath());
	if (file.open(QIODevice::WriteOnly)) {
		file.write(QJsonDocument(Notes()).toJson(QJsonDocument::Compact));
		if (!file.commit()) {
			LOG(("nanoGram Error: could not save notes."));
		}
	}
}

AnimationMode CurrentAnimationMode() {
	const auto value = Value("animations", 0);
	return (value > 0 && value < kAnimationModesCount)
		? AnimationMode(value)
		: AnimationMode::Normal;
}

void SetAnimationMode(AnimationMode mode) {
	SetValue("animations", int(mode));
	ApplyAnimationMode();
}

void ApplyAnimationMode() {
	const auto mode = CurrentAnimationMode();
	anim::SetDisabled(mode == AnimationMode::Off);
	anim::SetSlowMultiplier((mode == AnimationMode::ExtraSmooth)
		? 3
		: (mode == AnimationMode::Smooth)
		? 2
		: 1);
}

} // namespace Nano
